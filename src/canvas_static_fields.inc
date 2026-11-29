static HiddenCanvasIdle::FieldSlot canvas_deadline_static(const Class& pool, int cp, const char* type,
                                                         bool writable = false) {
    std::string cls, name, desc;
    if (cp <= 0 || size_t(cp) >= pool.cp.size() || pool.cp[cp].tag != 9 ||
        !pacing_resolve_member(pool, cp, cls, name, desc) || desc != type) return {};
    const auto found = VMS_CL(g_class_index).find(cls);
    if (found == VMS_CL(g_class_index).end() || VMS_CL(g_classes)[found->second].init_state != 2) return {};
    const auto* f = find_field(found->second, name, desc);
    if (!f || f->owner != found->second || !f->is_static || f->slot < 0 || (f->flags & 0x0040) ||
        (writable && (f->flags & 0x0010))) return {};
    return {f->owner, f->slot};
}

static const Value* canvas_deadline_static_value(HiddenCanvasIdle::FieldSlot field) {
    const auto& classes = VMS_CL(g_classes);
    if (field.owner < 0 || size_t(field.owner) >= classes.size()) return nullptr;
    const auto& owner = classes[field.owner];
    return owner.init_state == 2 && size_t(field.slot) < owner.statics.size() ? &owner.statics[field.slot] : nullptr;
}
