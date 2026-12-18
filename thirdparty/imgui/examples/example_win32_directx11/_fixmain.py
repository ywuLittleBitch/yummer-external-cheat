from pathlib import Path
p = Path("main.cpp")
s = p.read_text(encoding="utf-8")
old = """    hub_log("=== yummer hub exiting (%s) ===", rbx::g_features.panic_triggered ? "panic key" : "window closed");

    // Restore lighting/noclip gracefully on exit if attached
    rbx::g_sdk.set_local_noclip(false);
    rbx::g_sdk.apply_fullbright(false, 2.f, 0.f, false);
    rbx::g_sdk.apply_no_fog(false);"""
new = """    hub_log("=== yummer hub exiting (%s) ===", rbx::g_features.panic_triggered ? "panic key" : "window closed");

    rbx::g_features.stop_lock_thread_();

    // Restore lighting/noclip gracefully on exit if attached
    rbx::g_sdk.set_local_noclip(false);
    rbx::g_sdk.apply_fullbright(false, 2.f, 0.f, false);
    rbx::g_sdk.apply_no_fog(false);"""
assert old in s
p.write_text(s.replace(old, new), encoding="utf-8")
print("ok")
