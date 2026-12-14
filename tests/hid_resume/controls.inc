// Original six reviewer sequences (120 cases), followed by separate controls.
static void exercise_original(bool host){
    const auto starts=field("starts"),presses=field("presses"),releases=field("releases");
    const u64 l=HidNpadButton_StickL,x=HidNpadButton_X,a=HidNpadButton_A,b=HidNpadButton_B;
    const std::string seq=getenv("SEQUENCE")?getenv("SEQUENCE"):"ordinary";
    auto slot=instant_slot_paths(items[0].path,VMS_PLAT(g_rms_suite)).keyed;
    if(!std::filesystem::exists(slot))slot+=".previous";
    const auto prior=contents(slot);
    check(!prior.empty(),"loaded bytes available");
    g_keymap_id=VMS_PLAT(g_rms_suite);
    g_keymap_active=host_keymap::lookup(g_keymaps,g_keymap_id);
    pad(0);
    pad(l);
    check(g_keymap_editor.open&&g_keymap_editor.page==host_keymap::Page::SaveExit&&l3_host_resume_available()==host,"L3 visible");
    if(seq=="lheld"){
        pad(l); pad(l|x);
    }else if(seq=="focusheld"){
        pad(0); pad(0,false); pad(a); pad(a|x);
    }else if(seq=="preheld"){
        pad(0);pad(b);pad(0);pad(a);pad(a|l);pad(a);pad(a|x);
    }else if(seq=="newheld"){
        pad(0); pad(HidNpadButton_Up); pad(HidNpadButton_Up|x);
    }else if(seq=="simultaneous"){
        pad(0);pad(a|x);
    }else {
        pad(0);pad(0,false);pad(x);pad(x);pad(0);pad(b);pad(0);
        check(!g_keymap_editor.open&&VMS_EXEC(g_midlet_state)==MidletState::Paused&&field("starts")==starts,"B after focus return preserves pause");
        pad(l); pad(0); pad(x);
    }
    const bool wanted=host&&seq=="ordinary";
    const bool single=field("starts")==starts+1&&!g_keymap_editor.open&&!VMS_PLAT(g_host_paused);
    const bool kept=field("starts")==starts&&g_keymap_editor.open&&g_keymap_editor.was_paused==host&&VMS_PLAT(g_host_paused)&&VMS_PLAT(g_host_frozen236)!=host&&VMS_PLAT(g_audio).paused();
    check(contents(slot)==prior&&field("callbacksWhilePaused")==0&&field("presses")==presses,"no slot mutation or extra key across action");
    std::cout<<"RESULT seq="<<seq<<" host="<<host<<" wanted_resume="<<wanted<<" resumed="<<single<<" kept="<<kept<<" slot_intact=1"<<std::endl;
    check(wanted?single:kept,"raw isolated X required");
    if(!wanted){pad(0);if(host)pad(x);else pad(b);}
    if(host){pad(x);pad(x);}
    pad(0);
    check(field("presses")==presses&&field("releases")==releases,"HID press and release are both swallowed");
}

// PAD_ANY is modeled at the aggregate button mask, not at the HID driver.
// No button-down edge is introduced when one source hands a pressed X to another.
static void two_sources(u64 first, u64 second) { pad(first | second); }
static void exercise_extra(bool host, bool live, const std::string& seq) {
    const int starts=field("starts"),presses=field("presses"),releases=field("releases");
    const int delivered=field("delivered"),paused=field("paused");
    const u64 l=HidNpadButton_StickL,x=HidNpadButton_X,a=HidNpadButton_A,b=HidNpadButton_B;
    auto slot=instant_slot_paths(items[0].path,VMS_PLAT(g_rms_suite)).keyed;
    if(!std::filesystem::exists(slot))slot+=".previous";
    const auto prior=contents(slot);
    check(!prior.empty(),"active slot or journal is readable");
    g_keymap_id=VMS_PLAT(g_rms_suite);
    g_keymap_active=host_keymap::lookup(g_keymaps,g_keymap_id);
    pad(0);
    pad(l);
    const auto kept=[&] {
        return field("starts")==starts && g_keymap_editor.open &&
            g_keymap_editor.was_paused==host && VMS_PLAT(g_host_paused) &&
            VMS_PLAT(g_host_frozen236)!=host && VMS_PLAT(g_audio).paused() &&
            field("paused")==paused && field("delivered")==delivered &&
            VMS_EXEC(g_midlet_state)==(live ? MidletState::Active : MidletState::Paused);
    };
    const auto resumed=[&] {
        return field("starts")==starts+1 && !g_keymap_editor.open &&
            !VMS_PLAT(g_host_paused) && !VMS_PLAT(g_host_frozen236) &&
            !VMS_PLAT(g_audio).paused() && VMS_EXEC(g_midlet_state)==MidletState::Active;
    };
    const auto noLeak=[&] {
        check(contents(slot)==prior && !field("callbacksWhilePaused") &&
              field("presses")==presses && field("releases")==releases,
              "shortcut and repeats cannot reach Java or change the slot");
    };
    check(kept() && g_keymap_editor.page==host_keymap::Page::SaveExit &&
          l3_host_resume_available()==host,"L3 preserves overlay ownership");
    const bool clean=seq=="isolated" || seq=="fresh-transition";
    if(seq=="isolated") {
        pad(0); pad(x);
    } else if(seq=="fresh-transition") {
        // The L3 -> X transition itself may be the first sample in this surface.
        pad(x);
    } else if(seq=="drop-other") {
        pad(l|x); pad(x); pad(x);
    } else if(seq=="handoff") {
        pad(0); pad(0,false); two_sources(x,0); two_sources(x,x);
        two_sources(0,x); two_sources(0,x);
    } else if(seq=="split") {
        pad(0); pad(0,false); two_sources(a,0); two_sources(a,x);
        two_sources(0,x); two_sources(0,x);
    } else if(seq=="swallow") {
        pad(0); g_instant_reload_swallow=a; pad(a|x); pad(x); pad(x);
    } else if(seq=="touch") {
        pad(0); pad(x,true,1); pad(x); pad(x);
    } else if(seq=="multi-touch") {
        pad(0); pad(x,true,2); pad(x,true,1); pad(x);
    } else if(seq=="high-bit") {
        const u64 high=u64(1)<<34;
        pad(0); pad(0,false); pad(high); pad(high|x); pad(x);
    } else {
        check(false,"unknown HID sequence");
    }
    noLeak();
    std::cout<<"RESULT seq="<<seq<<" host="<<host<<" live="<<live
             <<" wanted_resume="<<(host&&clean)<<" resumed="<<resumed()
             <<" kept="<<kept()<<" slot_intact=1"<<std::endl;
    check(host&&clean ? resumed() : kept(),"only an isolated fresh X may release a host pause");
    if(!clean) {
        pad(0);
        check(kept(),"release itself has no action");
        pad(x);
        check(host ? resumed() : kept(),"fresh isolated X after rejected chord");
    }
    // Both duplicate sources and the held-button tail after success are inert.
    two_sources(x,x); two_sources(0,x); pad(x); pad(0);
    check(host ? resumed() : kept(),"exactly one startApp for a real host release");
    if(!host) {
        pad(b); pad(0);
        check(!g_keymap_editor.open && field("starts")==starts &&
              !VMS_PLAT(g_host_paused) && !VMS_PLAT(g_host_frozen236) &&
              VMS_PLAT(g_audio).paused()!=live &&
              VMS_EXEC(g_midlet_state)==(live ? MidletState::Active : MidletState::Paused),
              "B closes overlay without changing existing ownership");
    }
    noLeak();
}
static void exercise_sheet(bool host) {
    const auto seq=std::string(getenv("SEQUENCE"));
    if(seq.rfind("extra-",0)==0) exercise_extra(host,false,seq.substr(6));
    else exercise_original(host);
}
