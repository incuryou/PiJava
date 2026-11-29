#ifndef STARTUP_COMPAT_H
#define STARTUP_COMPAT_H

#include <cstdint>
#include <limits>

// Standalone C++17 model only: no VM, Java refs, clocks, globals or I/O.
// All inputs are immutable values. Actions describe work; they never perform it.
namespace startup_compat {
struct StartupToken {
  std::uint64_t launch = 0;
  std::uint64_t attempt = 0;
};
inline bool operator==(StartupToken a, StartupToken b) {
  return a.launch == b.launch && a.attempt == b.attempt;
}
inline bool operator!=(StartupToken a, StartupToken b) { return !(a == b); }

enum class StartupPolicy { PreserveDefault, ExplicitCompat };
enum class Phase { None, Creating, Starting, Succeeded, Paused, StopPending, Failed, Destroyed };
enum class EventKind {
  BeginAttempt, EnqueueSucceeded, CreationFailed, PublishCompletion,
  WorkerTerminated, HostFreeze, HostUnfreeze, HostPause, SelfPause,
  SelfDestroy, RequestResume, RequestExit, Reconcile, CleanupResult
};
enum class Disposition { Accepted, Duplicate, Stale, Invalid, Pending, Inert };
enum class Action {
  None, EnqueueWrapper, EnterActive, ParkSuite, DelegatePause,
  CleanupHostDestroy, CleanupNotifyOnly, CleanupFailure
};
enum class TerminalReason { None, Success, Retryable, EnqueueFailed, WrapperFailure, WorkerLostCompletion };

// Evidence supplied by the sole owner for this particular host turn. The
// reducer cannot independently prove runtime barriers or callback termination.
// Default construction is deliberately NOT a safe-boundary certificate.
struct SafeBoundary {
  bool owner = false;
  unsigned run_depth = 0;
  unsigned pump_depth = 0;
  unsigned paint_depth = 0;
  bool native_stack_clear = false;
  bool render_barrier_passed = false;
  bool prep_barrier_passed = false;
  bool no_executing_workers = false;
  bool is_safe() const {
    return owner && run_depth == 0 && pump_depth == 0 && paint_depth == 0 &&
           native_stack_clear && render_barrier_passed && prep_barrier_passed &&
           no_executing_workers;
  }
};

struct StartupState {
  StartupPolicy policy = StartupPolicy::PreserveDefault;
  StartupToken token{};
  Phase phase = Phase::None;
  // worker_id is an opaque prototype identity, never a Java ref/pointer.
  std::uint64_t worker_id = 0;
  bool worker_admitted = false;
  bool worker_terminated = false;
  bool host_frozen = false;
  bool self_pause_requested = false;
  bool host_pause_requested = false;
  bool resume_requested = false;
  bool exit_requested = false;
  bool self_destroy_requested = false;
  bool completion_pending = false;
  int completion_outcome = -1;
  unsigned completion_published = 0;
  unsigned completion_consumed = 0;
  bool worker_fault_pending = false;
  bool callback_completed = false;
  bool retry_requires_explicit = false;
  bool cleanup_pending = false;
  bool cleanup_inflight = false;
  std::uint64_t cleanup_sequence = 0;
  bool exit_completed = false;
  TerminalReason terminal_reason = TerminalReason::None;
};

struct StartupEvent {
  EventKind kind;
  StartupToken token;
  std::uint64_t worker_id = 0;
  unsigned worker_count = 0;
  bool helper_returned = false;
  bool identity_verified = false;
  int outcome = -1;
  SafeBoundary boundary{};
  bool cleanup_succeeded = false;
  std::uint64_t cleanup_sequence = 0;
};

// Value-only structured-log schema. No fabricated timestamps, Java refs or UI
// readiness: the future adapter must supply real monotonic time and UI evidence.
// Succeeded means callback outcome0, not gameplay/performance eligibility.
struct LogRecord {
  unsigned schema = 1;
  StartupToken token{};
  StartupPolicy policy = StartupPolicy::PreserveDefault;
  Phase phase = Phase::None;
  EventKind event = EventKind::BeginAttempt;
  Disposition disposition = Disposition::Inert;
  bool launch_enqueued = false;
  bool callback_completed = false;
  bool ui_allowed = false; // UI proof is explicitly outside Task 1.
  bool exit_requested = false;
  bool exit_completed = false;
  bool cleanup_pending = false;
  int outcome = -1;
  TerminalReason terminal_reason = TerminalReason::None;
};
struct Transition {
  StartupState state;
  Disposition disposition;
  Action action;
  LogRecord log;
};

// Caller owns globally non-reused launch generations. No reducer event can
// create a new launch or restore a terminal launch. This factory does not
// pretend to enforce process-global uniqueness without process-global storage.
inline StartupState startup_initial(StartupPolicy policy, std::uint64_t launch) {
  StartupState state;
  state.policy = policy;
  state.token.launch = launch;
  return state;
}

inline Transition startup_reduce(const StartupState& before, const StartupEvent& event) {
  StartupState state = before;
  Disposition disposition = Disposition::Accepted;
  Action action = Action::None;
  auto finish = [&]() {
    const LogRecord log{1, state.token, state.policy, state.phase, event.kind,
      disposition, state.worker_id != 0, state.callback_completed, false,
      state.exit_requested || state.self_destroy_requested, state.exit_completed,
      state.cleanup_pending, state.completion_outcome, state.terminal_reason};
    return Transition{state, disposition, action, log};
  };
  // Never inspect worker identity, outcome, or request payload until the token
  // has been checked. PreserveDefault does not participate in this protocol.
  if (state.policy == StartupPolicy::PreserveDefault) {
    disposition = Disposition::Inert;
    return finish();
  }
  if (event.token != state.token) {
    disposition = Disposition::Stale;
    return finish();
  }
  if (state.token.launch == 0) {
    disposition = Disposition::Invalid;
    return finish();
  }
  if (state.phase == Phase::Destroyed) {
    disposition = Disposition::Duplicate;
    return finish();
  }
  switch (event.kind) {
    case EventKind::BeginAttempt: {
      if (state.exit_requested || state.self_destroy_requested ||
          state.phase == Phase::StopPending || state.phase == Phase::Failed) {
        disposition = Disposition::Pending;
        break;
      }
      if (state.phase != Phase::None && state.phase != Phase::Paused) {
        disposition = Disposition::Duplicate;
        break;
      }
      if (state.token.attempt == std::numeric_limits<std::uint64_t>::max()) {
        disposition = Disposition::Invalid;
        break;
      }
      // The owner grants a new attempt explicitly, or on a later host turn
      // for a completed outcome0+self-pause coalesced application resume.
      // Outcome1 always requires a later explicit owner retry; never replay it.
      const auto token = StartupToken{state.token.launch, state.token.attempt + 1};
      const bool frozen = state.host_frozen;
      state = startup_initial(state.policy, token.launch);
      state.token = token;
      state.host_frozen = frozen;
      state.phase = Phase::Creating;
      action = Action::EnqueueWrapper;
      break;
    }
    case EventKind::EnqueueSucceeded:
      if (state.phase != Phase::Creating || !event.helper_returned) {
        disposition = Disposition::Invalid;
        break;
      }
      if (event.worker_count != 1 || !event.identity_verified || event.worker_id == 0) {
        disposition = Disposition::Invalid;
        state.phase = Phase::Failed;
        state.terminal_reason = TerminalReason::EnqueueFailed;
        state.cleanup_pending = true;
        break;
      }
      state.worker_id = event.worker_id;
      state.phase = Phase::Starting;
      state.worker_admitted = true;
      break;
    case EventKind::CreationFailed:
      if (state.phase != Phase::Creating) { disposition = Disposition::Invalid; break; }
      state.phase = Phase::Failed;
      state.terminal_reason = TerminalReason::EnqueueFailed;
      // No callback was admitted: do not fabricate callback-completed logs.
      state.cleanup_pending = true;
      break;
    case EventKind::PublishCompletion:
      if (event.worker_id == 0 || event.worker_id != state.worker_id) {
        disposition = Disposition::Invalid; break;
      }
      if (state.completion_published != 0) { disposition = Disposition::Duplicate; break; }
      if (state.phase != Phase::Starting || !state.worker_admitted ||
          state.worker_terminated || event.outcome < 0 || event.outcome > 2) {
        disposition = Disposition::Invalid; break;
      }
      state.completion_outcome = event.outcome;
      state.completion_published = 1;
      state.completion_pending = true;
      // Publication does not change phase, report reconciled callback completion,
      // enter Active, discard frames, or execute cleanup.
      break;
    case EventKind::WorkerTerminated:
      if (event.worker_id == 0 || event.worker_id != state.worker_id ||
          state.phase != Phase::Starting) { disposition = Disposition::Invalid; break; }
      if (state.worker_terminated) { disposition = Disposition::Duplicate; break; }
      state.worker_terminated = true;
      if (state.completion_published == 0) state.worker_fault_pending = true;
      break;
    case EventKind::HostFreeze:
    case EventKind::HostUnfreeze:
      if (state.phase == Phase::None || state.phase == Phase::Failed || state.phase == Phase::StopPending) {
        disposition = Disposition::Pending; break;
      }
      if (state.host_frozen == (event.kind == EventKind::HostFreeze)) disposition = Disposition::Duplicate;
      state.host_frozen = event.kind == EventKind::HostFreeze;
      break;
    case EventKind::HostPause:
      if (state.phase == Phase::Starting || state.phase == Phase::Creating) {
        state.host_frozen = true; // no pauseApp until startApp has terminated
      } else if (state.phase == Phase::Succeeded) {
        if (state.exit_requested || state.self_destroy_requested) {
          disposition = Disposition::Pending;
          break;
        }
        if (state.host_pause_requested) disposition = Disposition::Duplicate;
        state.host_pause_requested = true; // request only, even with a safe certificate
      } else disposition = Disposition::Pending;
      break;
    case EventKind::SelfPause:
      if (state.phase != Phase::Starting) { disposition = Disposition::Invalid; break; }
      if (state.self_pause_requested) disposition = Disposition::Duplicate;
      state.self_pause_requested = true;
      break;
    case EventKind::SelfDestroy:
    case EventKind::RequestExit: {
      if (state.phase == Phase::None) { disposition = Disposition::Invalid; break; }
      bool& requested = event.kind == EventKind::SelfDestroy ? state.self_destroy_requested : state.exit_requested;
      if (requested) disposition = Disposition::Duplicate;
      requested = true;
      state.resume_requested = false;
      state.host_pause_requested = false; // a terminal request supersedes ordinary pause
      // In particular, Starting and Creating stay put. Exit is not freeze.
      break;
    }
    case EventKind::RequestResume:
      if (state.exit_requested || state.self_destroy_requested || state.phase == Phase::StopPending || state.phase == Phase::Failed) {
        disposition = Disposition::Pending; break;
      }
      if (state.phase != Phase::Starting && state.phase != Phase::Creating && state.phase != Phase::Paused) {
        disposition = Disposition::Invalid; break;
      }
      if (state.resume_requested) disposition = Disposition::Duplicate;
      state.resume_requested = true;
      break;
    case EventKind::Reconcile: {
      if (!event.boundary.is_safe()) { disposition = Disposition::Pending; break; }
      if (state.phase == Phase::Starting && (state.completion_pending || state.worker_fault_pending)) {
        state.callback_completed = true;
        state.worker_admitted = false;
        if (state.completion_pending) {
          state.completion_pending = false;
          state.completion_consumed = 1;
          if (state.completion_outcome == 2) state.terminal_reason = TerminalReason::WrapperFailure;
          else if (state.completion_outcome == 1) state.terminal_reason = TerminalReason::Retryable;
          else state.terminal_reason = TerminalReason::Success;
        } else {
          state.worker_fault_pending = false;
          state.terminal_reason = TerminalReason::WorkerLostCompletion;
        }
        if (state.terminal_reason == TerminalReason::WrapperFailure || state.terminal_reason == TerminalReason::WorkerLostCompletion) {
          state.phase = Phase::Failed;
          state.cleanup_pending = true;
        } else if (state.completion_outcome == 1 || state.self_pause_requested) {
          state.phase = Phase::Paused;
          state.retry_requires_explicit = state.completion_outcome == 1;
          state.resume_requested = state.completion_outcome==0 && state.self_pause_requested && state.resume_requested;
          action = Action::ParkSuite;
        } else {
          state.phase = Phase::Succeeded;
          action = Action::EnterActive;
        }
      }
      const bool can_cleanup = state.callback_completed || state.terminal_reason == TerminalReason::EnqueueFailed;
      if ((state.exit_requested || state.self_destroy_requested) && can_cleanup) {
        state.phase = Phase::StopPending;
        state.cleanup_pending = true;
        action = Action::None; // no transient Active/Paused side effect before destroy
      }
      if (state.cleanup_pending && can_cleanup) {
        if (state.cleanup_inflight || state.cleanup_sequence == std::numeric_limits<std::uint64_t>::max()) {
          disposition = Disposition::Pending;
        } else {
          ++state.cleanup_sequence;
          state.cleanup_inflight = true;
          action = state.self_destroy_requested ? Action::CleanupNotifyOnly :
                   state.exit_requested ? Action::CleanupHostDestroy : Action::CleanupFailure;
        }
      } else if (state.phase == Phase::Succeeded && state.host_pause_requested &&
                 !state.exit_requested && !state.self_destroy_requested) {
        // Normal lifecycle dispatch obeys the same owner-boundary gate, after
        // terminal reconciliation. Never commit Paused at request publication.
        state.host_pause_requested = false;
        state.phase = Phase::Paused;
        action = Action::DelegatePause;
      }
      break;
    }
    case EventKind::CleanupResult:
      if (event.cleanup_sequence != state.cleanup_sequence) { disposition = Disposition::Stale; break; }
      if (!state.cleanup_pending || !state.cleanup_inflight ||
          (!state.callback_completed && state.terminal_reason != TerminalReason::EnqueueFailed)) {
        disposition = Disposition::Invalid; break;
      }
      if (!event.cleanup_succeeded) {
        state.cleanup_inflight = false;
        disposition = Disposition::Accepted; // still pending, retry only at a new safe turn
      } else if (!event.boundary.is_safe()) {
        disposition = Disposition::Pending; // success is not evidence of a safe boundary
      } else {
        state.phase = Phase::Destroyed;
        state.cleanup_pending = false;
        state.cleanup_inflight = false;
        state.exit_completed = state.exit_requested || state.self_destroy_requested;
      }
      break;
    default:
      disposition = Disposition::Invalid;
      break;
  }
  return finish();
}
} // namespace startup_compat
#endif
