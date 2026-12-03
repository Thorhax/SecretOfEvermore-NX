/* This title builds without netplay (setup --no-netplay), but the pinned
 * runner still references the netplay facade from the save-state menu and
 * the host. Without a netplay build there is no session, so these are the
 * true answers, not placeholders. */
int snes_netplay_active(void) { return 0; }
int snes_netplay_is_host(void) { return 0; }
int snes_netplay_menu_open(void) { return 0; }
int snes_netplay_menu_ready(void) { return 0; }
int snes_netplay_menu_load(int slot) { (void)slot; return 0; }
