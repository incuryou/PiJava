#pragma once

#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

struct MiremiFrameWaitMember {
    int tag = 0;
    std::string owner, name, desc;
};

struct MiremiFrameWaitProof {
    int start_clock_pc = -1, end_clock_pc = -1;
    int repaint_pc = -1, service_pc = -1, wait_pc = -1;
    int start_field_cp = 0, elapsed_field_cp = 0, owner_thread_cp = 0;
    int resume_prompt_field_cp = 0, period_ms = 0;
    int active_scene_field_cp = 0;
    std::uint16_t owner_thread_flags = 0x0042;
    bool valid() const { return wait_pc >= 0; }
};

// Member returns a typed symbolic CP reference. Field returns a nonzero
// identity for a field declared on the runner class with the exact flags.
// The runtime still checks the actual virtual Canvas targets and receiver.
template<class Member, class Field, class Literal, class Handlers, class Catch>
MiremiFrameWaitProof recognize_miremi_frame_wait(const std::vector<std::uint8_t>& code,
    std::uint16_t flags, std::string_view owner, Member member, Field field,
    Literal literal, const Handlers& handlers, Catch caught) {
    const bool short_layout = code.size() == 147;
    const bool null_scene_layout = code.size() == 107;
    const bool plain_owner_layout = code.size() == 143;
    const bool prompt_with_scene_check = code.size() == 264;
    const bool prompt_layout = prompt_with_scene_check || code.size() == 258;
    if ((!short_layout && !null_scene_layout && !plain_owner_layout && !prompt_layout) || flags != 0x0011 ||
        owner.empty() || handlers.size() != 3) return {};

    constexpr int cp = -1;
    constexpr int prefix[] = {
        // Save the running thread, check ownership and store the start clock on this.
        0xb8,cp,cp, 0x4c,0x2b,0x2a,0xb4,cp,cp, 0xa6,cp,cp,
        0x2a,0xb8,cp,cp,0xb5,cp,cp,
    };
    constexpr int short_update[] = {
        // Save this in local 2. The pause path skips the draw.
        0x2a,0x4d,0xb2,cp,cp, 0x99,0x00,0x2b,
        0x2c,0x4d,0xb2,cp,cp,0xb6,cp,cp,
        0x2c,0x59,0xb4,cp,cp,0x5a,0x04,0x60,0xb5,cp,cp,0x10,0x0a,0xa1,0x00,0x10,
        0xb8,cp,cp,0x99,0x00,0x0a,0x03,0xb3,cp,cp,0xb8,cp,cp,0xa7,0x00,0x13,
        0xb2,cp,cp,0xb9,cp,cp,0x01,0x00,
    };
    constexpr int null_scene_update[] = {
        // Both branches draw, but a null scene has no update or scene paint.
        0x2a,0x4d,0xb2,cp,cp,0xc6,0x00,0x0b,0xb2,cp,cp,0xb9,cp,cp,0x01,0x00,
    };
    constexpr int plain_owner_update[] = {
        // The static pause path resumes sound and bypasses repaint and service.
        0x2a,0x4d,0xb2,cp,cp,0x99,0x00,0x29,0xb2,cp,cp,0xb6,cp,cp,
        0xb8,cp,cp,0x9a,0x00,0x13,0x11,0x00,0xa0,0x11,0x01,0x40,0x11,0x01,0x40,0x06,
        0xb8,cp,cp,0x99,0x00,0x1b,0x03,0xb3,cp,cp,0xb8,cp,cp,0xa7,0x00,0x11,
        0xb2,cp,cp,0xb6,cp,cp,
    };
    constexpr int prompt_update[] = {
        // Save this in local 2. The resume path reads input and still draws.
        0x2a,0x59,0x4d,0xb4,cp,cp,0x99,0x00,0x99,0x2c,0x4e,
        0x12,cp,            0xb8,cp,cp,0x9a,0x00,0x7d,
        0x11,0x04,0x04,    0xb8,cp,cp,0x9a,0x00,0x74,
        0x11,0x09,0x00,    0xb8,cp,cp,0x9a,0x00,0x6b,
        0x11,0x10,0x10,    0xb8,cp,cp,0x9a,0x00,0x62,
        0x11,0x20,0x40,    0xb8,cp,cp,0x9a,0x00,0x59,
        0x05,               0xb8,cp,cp,0x9a,0x00,0x52,
        0x10,0x08,         0xb8,cp,cp,0x9a,0x00,0x4a,
        0x11,0x00,0x80,    0xb8,cp,cp,0x9a,0x00,0x41,
        0x11,0x02,0x00,    0xb8,cp,cp,0x9a,0x00,0x38,
        0x04,               0xb8,cp,cp,0x9a,0x00,0x31,
        0x12,cp,            0xb8,cp,cp,0x9a,0x00,0x29,
        0x12,cp,            0xb8,cp,cp,0x9a,0x00,0x21,
        0x12,cp,            0xb8,cp,cp,0x9a,0x00,0x19,
        0x12,cp,            0xb8,cp,cp,0x9a,0x00,0x11,
        0x03,0x03,0x11,0x00,0xf0,0x11,0x01,0x40,0xb8,cp,cp,0x99,0x00,0x12,
        0x2d,0xb4,cp,cp,0xb3,cp,cp,0x2d,0x03,0xb5,cp,cp,0xb8,cp,cp,0xa7,cp,cp,
    };
    constexpr int checked_prompt_scene[] = {
        0xb2,cp,cp,0xc6,0x00,0x0b,0xb2,cp,cp,0xb9,cp,cp,0x01,0x00,
    };
    constexpr int prompt_scene[] = {
        0xb2,cp,cp,0xb9,cp,cp,0x01,0x00,
    };
    constexpr int tail[] = {
        // Draw on local 2 (this), then replace the start field with elapsed.
        0x2c,0xb6,cp,cp,0x2c,0xb6,cp,cp,
        0x2a,0xb8,cp,cp,0x2a,0xb4,cp,cp,0x65,0xb5,cp,cp,
        0x2a,0xb4,cp,cp,0x14,cp,cp,0x94,0x9c,0x00,0x1d,
        // Lock this and wait for 50L minus elapsed. Release on either exit.
        0x2a,0x59,0x4d,0xc2,0x2a,0x14,cp,cp,0x2a,0xb4,cp,cp,0x65,0xb6,cp,cp,
        0x2c,0xc3,0xa7,0x00,0x0b,0x4e,0x2c,0xc3,0x2d,0xbf,
        0xb8,cp,cp,0xa7,cp,cp,0x59,0x4d,0xb6,cp,cp,0xa7,cp,cp,0xb1,
    };
    static_assert(std::size(prefix) + std::size(short_update) + std::size(tail) == 147);
    static_assert(std::size(prefix) + std::size(null_scene_update) + std::size(tail) == 107);
    static_assert(std::size(prefix) + std::size(plain_owner_update) + std::size(tail) == 143);
    static_assert(std::size(prefix) + std::size(prompt_update) + std::size(checked_prompt_scene) + std::size(tail) == 264);
    static_assert(std::size(prefix) + std::size(prompt_update) + std::size(prompt_scene) + std::size(tail) == 258);

    const int draw = int(code.size() - std::size(tail));
    auto matches = [&](int start, const auto& shape) {
        for (int wanted : shape) {
            if (wanted != cp && code[start] != wanted) return false;
            ++start;
        }
        return true;
    };
    if (!matches(0, prefix) || !matches(draw, tail)) return {};
    if ((short_layout && !matches(19, short_update)) ||
        (null_scene_layout && !matches(19, null_scene_update)) ||
        (plain_owner_layout && !matches(19, plain_owner_update))) return {};
    if (prompt_layout && (!matches(19, prompt_update) ||
        (prompt_with_scene_check ? !matches(178, checked_prompt_scene) : !matches(178, prompt_scene)))) return {};

    auto operand = [&](int pc) { return (int(code[pc + 1]) << 8) | code[pc + 2]; };
    auto target = [&](int pc) {
        const int offset = operand(pc);
        return pc + offset - ((offset & 0x8000) ? 0x10000 : 0);
    };
    if (target(9) != int(code.size()) - 1 || target(draw + 60) != 4 || target(draw + 68) != 4 ||
        (prompt_layout && target(175) != draw)) return {};

    auto handler = [&](int index, int start, int end, int destination, const char* type) {
        const auto& h = handlers[index];
        return h.start == start && h.end == end && h.pc == destination &&
            (type ? h.catch_cp > 0 && caught(h.catch_cp, type) : h.catch_cp == 0);
    };
    const int wait = draw + 44;
    if (!handler(0, wait - 9, wait + 5, wait + 8, nullptr) ||
        !handler(1, wait + 8, wait + 11, wait + 8, nullptr) ||
        !handler(2, 12, wait + 16, wait + 19, "java/lang/Exception")) return {};

    auto ref = [&](int pc) { return member(operand(pc)); };
    auto call = [&](int pc, std::string_view clazz, std::string_view name, std::string_view desc) {
        const auto target = ref(pc);
        return target.tag == 10 && target.owner == clazz && target.name == name && target.desc == desc;
    };
    auto same_field = [&](std::initializer_list<int> sites, const char* desc, std::uint16_t access) {
        const auto identity = field(operand(*sites.begin()), desc, access);
        if (!identity) return false;
        for (int site : sites)
            if (field(operand(site), desc, access) != identity) return false;
        return true;
    };
    const auto clock = "java/lang/System";
    const std::uint16_t worker_flags = plain_owner_layout ? 0x0002 : 0x0042;
    if (!call(0, "java/lang/Thread", "currentThread", "()Ljava/lang/Thread;") ||
        !call(13, clock, "currentTimeMillis", "()J") ||
        !call(draw + 9, clock, "currentTimeMillis", "()J") ||
        !call(draw + 1, owner, "repaint", "()V") ||
        !call(draw + 5, owner, "serviceRepaints", "()V") ||
        !call(wait, "java/lang/Object", "wait", "(J)V") ||
        !call(draw + 57, "java/lang/Thread", "yield", "()V") ||
        !call(draw + 65, "java/lang/Exception", "printStackTrace", "()V") ||
        !field(operand(6), "Ljava/lang/Thread;", worker_flags) ||
        !same_field({16, draw + 13, draw + 17, draw + 21, draw + 40}, "J", 0x0002) ||
        !literal(operand(draw + 24), 5, 50) || !literal(operand(draw + 36), 5, 50)) return {};

    auto object_receiver = [](const MiremiFrameWaitMember& slot, const MiremiFrameWaitMember& method, int tag) {
        return slot.tag == 9 && method.tag == tag && !method.owner.empty() && !method.name.empty() &&
            method.desc == "()V" && slot.desc == "L" + method.owner + ";";
    };
    if (short_layout) {
        const auto scene = ref(67);
        const auto ready = ref(51);
        if (!same_field({21, 58}, "Z", 0x000a) || !same_field({37, 43}, "I", 0x0002) ||
            !object_receiver(ref(29), ref(32), 10) || !object_receiver(scene, ref(70), 11) ||
            !field(operand(67), scene.desc.c_str(), 0x0009) ||
            ready.tag != 10 || ready.owner.empty() || ready.name.empty() || ready.desc != "()Z" ||
            !call(61, ready.owner, ready.name, "()V")) return {};
    } else if (null_scene_layout) {
        const auto scene = ref(21);
        if (!object_receiver(scene, ref(30), 11) ||
            !same_field({21, 27}, scene.desc.c_str(), 0x0009)) return {};
    } else if (plain_owner_layout) {
        const auto scene = ref(65);
        const auto ready = ref(33);
        const auto touch = ref(49);
        if (!same_field({21, 56}, "Z", 0x0009) ||
            !object_receiver(ref(27), ref(30), 10) || !object_receiver(scene, ref(68), 10) ||
            !field(operand(65), scene.desc.c_str(), 0x000a) ||
            ready.tag != 10 || ready.owner.empty() || ready.name.empty() || ready.desc != "()Z" ||
            !call(59, ready.owner, ready.name, "()V") ||
            touch.tag != 10 || touch.owner.empty() || touch.name.empty() || touch.desc != "(IIII)Z") return {};
    } else {
        const auto paused = field(operand(22), "Z", 0x0002);
        const auto sound = field(operand(161), "Z", 0x0002);
        const auto saved_sound = ref(164);
        const auto scene = ref(178);
        if (!paused || !sound || paused == sound || field(operand(169), "Z", 0x0002) != paused ||
            saved_sound.tag != 9 || saved_sound.owner.empty() || saved_sound.owner == owner ||
            saved_sound.desc != "Z" || !object_receiver(scene, ref(prompt_with_scene_check ? 187 : 181), 11)) return {};
        if (prompt_with_scene_check) {
            if (!same_field({178, 184}, scene.desc.c_str(), 0x000a)) return {};
        } else if (!field(operand(178), scene.desc.c_str(), 0x0009)) return {};
        const auto input = ref(32);
        if (input.owner.empty() || input.name.empty()) return {};
        for (int site : {32, 41, 50, 59, 68, 75, 83, 92, 101, 108, 116, 124, 132, 140})
            if (!call(site, input.owner, input.name, "(I)Z")) return {};
        const auto touch = ref(154);
        if (touch.tag != 10 || touch.owner != input.owner || touch.name.empty() ||
            touch.desc != "(IIII)Z" || !call(172, touch.owner, touch.name, "()V")) return {};
        if (!literal(code[31], 3, 49184) || !literal(code[115], 3, 32768) ||
            !literal(code[123], 3, 65536) || !literal(code[131], 3, 524288) ||
            !literal(code[139], 3, 262144)) return {};
    }

    MiremiFrameWaitProof proof;
    proof.start_clock_pc = 13;
    proof.end_clock_pc = draw + 9;
    proof.repaint_pc = draw + 1;
    proof.service_pc = draw + 5;
    proof.wait_pc = wait;
    proof.start_field_cp = operand(16);
    proof.elapsed_field_cp = operand(draw + 17);
    proof.owner_thread_cp = operand(6);
    proof.resume_prompt_field_cp = prompt_layout ? operand(22) : 0;
    proof.active_scene_field_cp = null_scene_layout ? operand(21) : 0;
    proof.owner_thread_flags = worker_flags;
    proof.period_ms = 50;
    return proof;
}
