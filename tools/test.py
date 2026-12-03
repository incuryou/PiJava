#!/usr/bin/env python3
"""Execute regressions inside this interpreter, never on the host Java runtime."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import tempfile
import build
import native_suite

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--sanitize', action='store_true', help='AddressSanitizer and undefined-behavior checks')
parser.add_argument('--skip-build', action='store_true', help='use the already rebuilt romfs/classes')
parser.add_argument('--shard-count', type=int, default=1, help='partition tests across isolated source copies (default: 1)')
parser.add_argument('--shard-index', type=int, default=0, help='zero-based partition index; use a separate source copy per process')
args = parser.parse_args()
if args.shard_count < 1 or not 0 <= args.shard_index < args.shard_count:
    parser.error('require shard-count >= 1 and 0 <= shard-index < shard-count')

def selected(index, shard_index, shard_count):
    return index % shard_count == shard_index
build.BUILD.mkdir(exist_ok=True)
compiler = build.java_compiler(None)
if not args.skip_build:
    build.rebuild_java(compiler)
classes = build.BUILD / 'test-classes'
classes.mkdir(exist_ok=True)
sources = sorted((build.ROOT / 'tests' / 'java').glob('*.java'))
sources += [build.ROOT / 'tests/runtime_fit22/EventPaintChecks.java']
# Micro3DRenderChecks exercises the bundled demo; it must be in the same compile.
sources += [build.ROOT / 'examples/Micro3DRenderDemo/Micro3DRenderDemo.java']
build.run('Compiling custom-VM tests', compiler + ['-source', '8', '-target', '8',
    '-bootclasspath', build.ROOT / 'romfs/classes', '-classpath', build.ROOT / 'romfs/classes',
    '-encoding', 'UTF-8', '-d', classes] + sources)
flags = ['-O1', '-g', '-fsanitize=address,undefined,float-cast-overflow', '-fno-omit-frame-pointer', '-fno-sanitize-recover=all'] if args.sanitize else ['-O2']
puff = build.BUILD / ('test-puff-san.o' if args.sanitize else 'test-puff.o')
runner = build.BUILD / ('runtime_checks-san' if args.sanitize else 'runtime_checks')
raster_line = build.BUILD / ('test-raster-line-san.o' if args.sanitize else 'test-raster-line.o')
build.run('Compiling test raster lines', [build.executable('g++'), *flags, '-std=c++17', '-fno-exceptions',
    '-c', build.ROOT / 'src/raster_line.cpp', '-o', raster_line])
build.run('Compiling test decompressor', [build.executable('gcc')] + flags + ['-c', build.ROOT / 'src/puff.c', '-o', puff])
build.run('Compiling interpreter test harness', [build.executable('g++')] + flags + ['-std=c++17', '-fno-exceptions',
    '-DJ2ME_SEPARATE_RASTER_LINE', '-I'+str(build.ROOT / 'src'), build.ROOT / 'tests/runtime_checks.cpp', puff, raster_line, '-o', runner])
results = []
for test_index, name in enumerate(['M3GChecks', 'NativeChecks', 'VmChecks', 'TimeRandomChecks', 'ByteValueChecks', 'IntegerChecks', 'LongChecks', 'ShortChecks', 'IoChecks', 'AbiMediaChecks', 'SchedulerChecks', 'ArrayChecks', 'ArrayNativeChecks', 'ThreadChecks', 'ThreadCallbackChecks', 'ThreadGcChecks', 'ClassInitChecks', 'ThrowableChecks', 'ThrowableGcChecks', 'VolumeControlChecks', 'SamsungLcdLightChecks', 'VendorDeviceChecks', 'OptionalStandardApiChecks', 'ZipNativeChecks', 'RmsReadChecks', 'PngHeaderChecks', 'YieldFrameChecks', 'PaintSchedulingChecks', 'MathEncodingChecks', 'ConnectionAbiChecks', 'RmsLifecycleChecks', 'NativeMediaChecks', 'UiChecks', 'ClassReflectChecks']):
    if not selected(test_index, args.shard_index, args.shard_count):
        continue
    before = time.monotonic()
    proc = subprocess.run([str(runner), name], cwd=build.ROOT, capture_output=True, text=True, timeout=30)
    item = dict(test=name, passed=proc.returncode == 0, seconds=round(time.monotonic()-before, 4), stdout=proc.stdout, stderr=proc.stderr)
    if name == 'ThrowableChecks':
        item['console_log_verified'] = all(marker in proc.stderr for marker in
            ['JAVA java.lang.Exception: 标准输出中文标记', 'JAVA java.lang.Exception: 默认错误中文标记', 'ThrowableChecks.systemStreams'])
        item['passed'] = item['passed'] and item['console_log_verified']
    results.append(item)
    print(proc.stdout.strip() or proc.stderr.strip(), flush=True)
for test_index, (name, source, link_puff) in enumerate([('CooperativeSleepBudgetChecks', 'cooperative_sleep_budget_checks.cpp', False),
                                ('JitPrimitiveStoreChecks', 'jit_primitive_store_checks.cpp', False),
                                ('JitPoolExitChecks', 'jit_pool_exit_checks.cpp', False),
                                ('JitPrimitiveStoreVmChecks', 'jit_primitive_store_vm_checks.cpp', True),
                                ('HostFontChecks', 'host_font_checks.cpp', False),
                                ('PlaytimeChecks', 'playtime_checks.cpp', False),
                                ('PlaytimeMenuChecks', 'playtime_menu_checks.cpp', False),
                                ('MenuSortChecks', 'menu_sort_checks.cpp', False),
                                ('FarmStartupChecks', 'farm_startup_checks.cpp', False),
                                ('HostMenuChecks', 'host_menu_checks.cpp', False),
                                ('HostMenuRowMarkerChecks', 'host_menu_row_marker_checks.cpp', False),
                                ('HostMenuScrollPixelChecks', 'host_menu_scroll_pixel_checks.cpp', False),
                                ('MenuScanPolicyChecks', 'menu_scan_policy_checks.cpp', False),
                                ('MenuPresentPaceChecks', 'menu_present_pace_checks.cpp', False),
                                ('MenuComposeIdleChecks', 'menu_compose_idle_checks.cpp', False),
                                ('MenuAcquireLogChecks', 'menu_acquire_log_checks.cpp', False),
                                ('MenuIoChecks', 'menu_io_checks.cpp', False),
                                ('MenuPackChecks', 'menu_pack_checks.cpp', False),
                                ('MenuBrowseIoChecks', 'menu_browse_io_checks.cpp', True),
                                ('MenuPackFillChecks', 'menu_pack_fill_checks.cpp', True),
                                ('MenuSubmitPolicyChecks', 'menu_submit_policy_checks.cpp', False),
                                ('MenuIconPageChecks', 'menu_icon_page_checks.cpp', True),
                                ('MenuPageStressChecks', 'menu_page_stress_checks.cpp', False),
                                ('HostMenuSettingsChecks', 'host_menu_settings_checks.cpp', False),
                                ('PerGameViewChecks', 'per_game_view_checks.cpp', False),
                                ('GameViewDefaultsChecks', 'gameview_defaults_checks.cpp', False),
                                ('HostSkinChecks', 'host_skin_checks.cpp', False),
                                ('RasterChecks', 'raster_checks.cpp', True),
                                ('StarMapBoundsChecks', 'star_map_bounds_checks.cpp', True),
                                ('GraphicsProfileChecks', 'graphics_profile_checks.cpp', False),
                                ('StreamIntrinsicChecks', 'stream_intrinsic_checks.cpp', True),
                                ('PollGateChecks', 'poll_gate_checks.cpp', True),
                                ('LongWaitPreservationChecks', 'long_wait_preservation_checks.cpp', True),
                                ('PixelRegionVmChecks', 'runtime_fit18/pixel_region_vm_checks.cpp', True),
                                ('FrameScheduleBudgetChecks', 'frame_schedule_budget_checks.cpp', False),
                                ('PaintStatsChecks', 'paint_stats_checks.cpp', False),
                                ('RuntimeProfileChecks', 'runtime_profile_checks.cpp', False),
                                ('PresentationChecks', 'presentation_checks.cpp', False),
                                ('SuiteIdentityChecks', 'suite_identity_checks.cpp', False),
                                ('RasterPrimitivesChecks', 'raster_primitives_checks.cpp', False),
                                ('AudioEngineChecks', 'audio_engine_checks.cpp', False),
                                ('SwitchAudioMock', 'switch_audio_mock.cpp', False),
                                ('SwitchAudioReplenishMock', 'switch_audio_replenish_mock.cpp', False),
                                ('SwitchAudioPauseMock', 'switch_audio_pause_mock.cpp', False),
                                ('PlatformHostChecks', 'platform_host_checks.cpp', True),
                                ('MediaEventChecks', 'media_event_checks.cpp', True),
                                ('GraphicsImageChecks', 'graphics_image_checks.cpp', True),
                                ('JpegImageChecks', 'jpeg_image_checks.cpp', True),
                                ('LifecycleChecks', 'lifecycle_checks.cpp', True),
                                ('FrameScheduleChecks', 'frame_schedule_checks.cpp', True),
                                ('PaceChecks', 'pace_checks.cpp', False),
                                ('SpeedPaceChecks', 'speed_pace_checks.cpp', False),
                                ('PollRegimeChecks', 'poll_regime_checks.cpp', False),
                                ('HeldRateChecks', 'held_rate_checks.cpp', False),
                                ('SpeedIntegrationChecks', 'speed_integration_checks.cpp', True),
                                ('GameCanvasGcChecks', 'gamecanvas_gc_checks.cpp', True),
                                ('InstantStateChecks', 'instant_state_checks.cpp', True),
                                ('Compat217Checks', 'compat217_checks.cpp', True),
                                ('JitRegionStaleGuard', 'jit_stale_guard_checks.cpp', True),
                                ('JitNegativeDepthGlue', 'jit_negative_depth_checks.cpp', True),
                                ('RuntimeStatsBaseline', 'runtime_stats_baseline_checks.cpp', True),
                                ('SpeedTimerPacing', 'speed_timer_pacing_checks.cpp', True),
                                ('JitLastExitReset', 'jit_last_exit_reset_checks.cpp', True),
                                ('JitBadExitSideEffects', 'jit_bad_exit_side_effect_checks.cpp', True),
                                ('JitStaleLogLimit', 'jit_stale_log_limit_checks.cpp', True),
                                ('PresentNewContentCount', 'present_new_content_checks.cpp', True),
                                ('JitLeafReinstallAccounting', 'jit_leaf_accounting_checks.cpp', True),
                                ('JitLeafSelfTestGuard', 'jit_leaf_selftest_guard_checks.cpp', True),
                                ('JitOverlapAdmissionChecks', 'runtime_fit20/jit_overlap_checks.cpp', True),
                                ('LoopReentryVmChecks', 'runtime_fit21/loop_reentry_checks.cpp', True),
                                ('EventFrameSleepChecks', 'runtime_fit21/event_frame_sleep_checks.cpp', True),
                                ('StringIndexCoreChecks', 'runtime_fit22/string_index_core_checks.cpp', False),
                                ('StringIndexVmChecks', 'runtime_fit22/string_index_vm_checks.cpp', True),
                                ('EventPaintChecks', 'runtime_fit22/event_paint_checks.cpp', True),
                                ('CityMonitorContinuationChecks', 'city_monitor_continuation_checks.cpp', True),
                                ('PrimitiveBufferPoolChecks', 'runtime_fit20/primitive_pool_review_checks.cpp', False),
                                ('ArrayPayloadReuseChecks', 'runtime_fit20/array_payload_full_checks.cpp', True),
                                ('JitReadLeafIcChecks', 'jit_readleaf_ic_checks.cpp', True),
                                ('P123FieldIfaceChecks', 'p123_field_iface_checks.cpp', True),
                                ('P123MidiTolerantChecks', 'p123_midi_tolerant_checks.cpp', False),
                                ('P123PngRelaxChecks', 'p123_png_relax_checks.cpp', True),
                                ('P123DiagChecks', 'p123_diag_checks.cpp', True),
                                ('P123PollRejectChecks', 'p123_poll_reject_checks.cpp', True),
                                ('P123FormItemsChecks', 'p123_form_items_checks.cpp', True),
                                ('P124ResFallbackChecks', 'p124_res_fallback_checks.cpp', True),
                                ('P124PollFuseAdaptiveChecks', 'p124_poll_fuse_adaptive_checks.cpp', False),
                                ('P124PollFuseRuntimeChecks', 'p124_poll_fuse_runtime_checks.cpp', True),
                                ('P124CallbackBoundaryChecks', 'p124_callback_boundary_checks.cpp', True),
                                ('LongFrameSleepChecks', 'long_frame_sleep_checks.cpp', False),
                                ('AdaptiveCompensatedSleepChecks', 'AdaptiveCompensatedSleepChecks.cpp', False),
                                ('FlushRemainderSleepChecks', 'FlushRemainderSleepChecks.cpp', False),
                                ('SyncCanvasPollChecks', 'SyncCanvasPollChecks.cpp', False),
                                ('BufferLeadSleepChecks', 'BufferLeadSleepChecks.cpp', False),
                                ('ElapsedRepaintPollChecks', 'ElapsedRepaintPollChecks.cpp', False),
                                ('StatefulTimerRepaintChecks', 'StatefulTimerRepaintChecks.cpp', False),
                                ('PaintBracketSleepChecks', 'PaintBracketSleepChecks.cpp', False),
                                ('ArrayAckFrameChecks', 'ArrayAckFrameChecks.cpp', False),
                                ('LockedAckFrameChecks', 'LockedAckFrameChecks.cpp', False),
                                ('FixedTickBatchChecks', 'FixedTickBatchChecks.cpp', False),
                                ('SplitMonitorFrameWaitChecks', 'SplitMonitorFrameWaitChecks.cpp', False),
                                ('SplitSleepCycleChecks', 'SplitSleepCycleChecks.cpp', False),
                                ('SerialPrepaintChecks', 'SerialPrepaintChecks.cpp', False),
                                ('FloorWorkerWaitChecks', 'FloorWorkerWaitChecks.cpp', False),
                                ('FloorWorkerWaitRuntimeChecks', 'FloorWorkerWaitRuntimeChecks.cpp', True),
                                ('GuardedFlushWaitRuntimeChecks', 'GuardedFlushWaitRuntimeChecks.cpp', True),
                                ('LongFrameSleepRuntimeChecks', 'long_frame_sleep_runtime_checks.cpp', True),
                                ('SplitFrameSleepRuntimeChecks', 'SplitFrameSleepRuntimeChecks.cpp', True),
                                ('RepeatedFrameSleepChecks', 'RepeatedFrameSleepChecks.cpp', True),
                                ('AsyncSelfMonitorFrameWaitChecks', 'AsyncSelfMonitorFrameWaitChecks.cpp', True),
                                ('AsyncWorkerFrameWaitChecks', 'AsyncWorkerFrameWaitChecks.cpp', False),
                                ('AsyncWorkerFrameWaitRuntimeChecks', 'AsyncWorkerFrameWaitRuntimeChecks.cpp', True),
                                ('VisibleLocalFrameWaitChecks', 'VisibleLocalFrameWaitChecks.cpp', False),
                                ('ControllerCombatSleepChecks', 'ControllerCombatSleepChecks.cpp', True),
                                ('SerialWorkerFrameWaitRuntimeChecks', 'SerialWorkerFrameWaitRuntimeChecks.cpp', True),
                                ('LongFrameSleepVmChecks', 'long_frame_sleep_vm_checks.cpp', True),
                                ('SyncPrefixWaitVmChecks', 'sync_prefix_wait_vm_checks.cpp', True),
                                ('SyncPrefixWaitRuntimeChecks', 'sync_prefix_wait_runtime_checks.cpp', True),
                                ('LocalSleepGateChecks', 'local_sleep_gate_checks.cpp', False),
                                ('AcknowledgedRepaintGateChecks', 'AcknowledgedRepaintGateChecks.cpp', False),
                                ('AcknowledgedRepaintResetChecks', 'AcknowledgedRepaintResetChecks.cpp', True),
                                ('VisibleBranchFrameWaitChecks', 'VisibleBranchFrameWaitChecks.cpp', False),
                                ('FlushRepeatWaitChecks', 'FlushRepeatWaitChecks.cpp', False),
                                ('RelayFrameSleepChecks', 'RelayFrameSleepChecks.cpp', False),
                                ('RelayFrameSleepRuntimeChecks', 'RelayFrameSleepRuntimeChecks.cpp', True),
                                ('LocalSleepGateVmChecks', 'local_sleep_gate_vm_checks.cpp', True),
                                ('LocalSleepGateRuntimeChecks', 'local_sleep_gate_runtime_checks.cpp', True),
                                ('RepaintYieldDeadlineRuntimeChecks', 'RepaintYieldDeadlineRuntimeChecks.cpp', True),
                                ('AsyncRepaintPollRuntimeChecks', 'AsyncRepaintPollRuntimeChecks.cpp', True),
                                ('PaintFieldPacingRuntimeChecks', 'PaintFieldPacingRuntimeChecks.cpp', True),
                                ('FaultedPaintCompletionChecks', 'faulted_paint_completion_checks.cpp', True),
                                ('P125ZipToleranceChecks', 'p125_zip_tolerance_checks.cpp', True),
                                ('P125StartupSyncServiceChecks', 'p125_startup_sync_service_checks.cpp', True),
                                ('P125StartupInputChecks', 'p125_startup_input_checks.cpp', True),
                                ('P125PureWaitProverChecks', 'p125_pure_wait_prover_checks.cpp', False),
                                ('SpinEntryChecks', 'spin_entry_checks.cpp', True),
                                ('P125PureWaitRuntimeChecks', 'p125_pure_wait_runtime_checks.cpp', True),
                                ('P125PureWaitVmChecks', 'p125_pure_wait_vm_checks.cpp', True),
                                ('PureWaitInnerChecks', 'pure_wait_inner_checks.cpp', False),
                                ('PollRecoveryChecks', 'poll_recovery_checks.cpp', False),
                                ('PollObservationChecks', 'poll_observation_checks.cpp', True),
                                ('FrameWaitRetryChecks', 'frame_wait_retry_checks.cpp', True),
                                ('FieldElapsedPollChecks', 'field_elapsed_poll_checks.cpp', False),
                                ('FieldElapsedPollRuntimeChecks', 'field_elapsed_poll_runtime_checks.cpp', True),
                                ('UntimedPeerWaitChecks', 'untimed_peer_wait_checks.cpp', True),
                                ('YieldTrampolineChecks', 'yield_trampoline_checks.cpp', True),
                                ('DirectThreadWaitChecks', 'direct_thread_wait_checks.cpp', False),
                                ('DirectThreadWaitRuntimeChecks', 'direct_thread_wait_runtime_checks.cpp', True),
                                ('InterpreterGcChecks', 'interpreter_gc_checks.cpp', True),
                                ('NativeGcRecoveryChecks', 'native_gc_recovery_checks.cpp', True),
                                ('ApiStateBindingChecks', 'api_state_binding_checks.cpp', True),
                                ('SpriteCollisionChecks', 'sprite_collision_checks.cpp', True),
                                ('LegacySpriteStateChecks', 'legacy_sprite_state_checks.cpp', True),
                                ('GuardedPeerWaitChecks', 'guarded_peer_wait_checks.cpp', True),
                                ('StartupDisplayableChecks', 'startup_displayable_checks.cpp', True),
                                ('RasterLineChecks', 'raster_line_checks.cpp', False),
                                ('Micro3DTargetBridgeChecks', 'runtime_fit32/micro3d_bridge_checks.cpp', True),
                                ('J2S5PayloadChecks', 'j2s5_payload_checks.cpp', False),
                                ('JitFallthroughChecks', 'jit_fallthrough_checks.cpp', False),
                                ('InputEdgeIdle60Checks', 'input_edge_idle60_checks.cpp', True),
                                ('M3GAsyncImageTargetChecks', 'runtime_cpu_raster/async_image_target_checks.cpp', True)]):
    if not selected(test_index, args.shard_index, args.shard_count):
        continue
    binary = build.BUILD / (name + ('-san' if args.sanitize else ''))
    if not native_suite.supported(name):
        continue
    extra_flags, objects = native_suite.compiler_inputs(name,link_puff,puff,raster_line)
    build.run('Compiling ' + name, [build.executable('g++'), *flags, '-std=c++17', '-fno-exceptions',
        '-I'+str(build.ROOT / 'tests/mock_switch'), *extra_flags, build.ROOT / 'tests' / source,
        *objects,'-o',binary])
    with tempfile.TemporaryDirectory(prefix='j2me-check-') as directory:
        for suffix, arguments in native_suite.invocations(name,build.ROOT,classes,directory):
            before = time.monotonic()
            proc = subprocess.run([str(binary), *arguments], cwd=build.ROOT, capture_output=True, text=True,
                                  timeout=90 if name in ('PollGateChecks','LocalSleepGateVmChecks','SyncPrefixWaitVmChecks','MenuPackFillChecks') else 30)
            results.append(dict(test=name+suffix, passed=proc.returncode == 0, seconds=round(time.monotonic()-before, 4),
                                stdout=proc.stdout, stderr=proc.stderr))
            print(proc.stdout.strip() or proc.stderr.strip(), flush=True)
if selected(0,args.shard_index,args.shard_count):
    before = time.monotonic()
    with tempfile.TemporaryDirectory(prefix='pijava-pure-cfg-') as directory:
        proc = subprocess.run([sys.executable,str(build.ROOT/'tools/test_pure_cfg_runtime.py'),
                               '--source',str(build.ROOT),'--out',str(Path(directory)/'checks')],
                              cwd=build.ROOT,capture_output=True,text=True,timeout=300)
    results.append(dict(test='PureCfgRuntime',passed=proc.returncode==0,seconds=round(time.monotonic()-before,4),
                        stdout=proc.stdout,stderr=proc.stderr))
    print(proc.stdout.strip() or proc.stderr.strip(),flush=True)
if selected(0,args.shard_index,args.shard_count):
    build.run('Checking playtime Switch wiring (static, not hardware)',[sys.executable,build.ROOT/'tests/test_playtime_integration.py'])
    build.run('Checking production exit history refresh',[sys.executable,build.ROOT/'tools/test_exit_history.py'])
    build.run('Checking production continue cache preparation',[sys.executable,build.ROOT/'tools/test_continue_prepare.py'])
    build.run('Checking host menu/configuration failure boundaries',[sys.executable,build.ROOT/'tools/test_host_menu_regressions.py'])
if selected(0,args.shard_index,args.shard_count):
    build.run('Checking synchronous menu rollback',[sys.executable,build.ROOT/'tests/menu_sync_checks.py',*(['--sanitize'] if args.sanitize else [])])
output = build.BUILD / ('test-results-sanitized.json' if args.sanitize else 'test-results.json')
if args.shard_count != 1:
    output = output.with_name(output.stem + '-shard-' + str(args.shard_index) + '-of-' + str(args.shard_count) + output.suffix)
output.write_text(json.dumps(dict(version=build.VERSION, shard_count=args.shard_count, shard_index=args.shard_index, sanitized=args.sanitize, asan_options=os.environ.get("ASAN_OPTIONS", ""), results=results), indent=2)+'\n')
print('Results:', output)
sys.exit(0 if all(item['passed'] for item in results) else 1)
