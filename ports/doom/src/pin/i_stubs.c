/*
 * i_stubs.c - the parts of Crispy Doom's platform interface a console
 * without SDL, a desktop, networking or a joystick API does not need:
 * input (i_input.h, i_joystick.h: i_pin.c feeds the events), file globbing
 * (no autoload folders), ENDOOM, and the unused network transports.
 * The local Duo client is in i_duo.c. Copyright (C) 2026 The Pinstant authors. Part of the GPL-2.0
 * Doom engine port (ports/doom).
 */
#include <stdlib.h>
#include "doomtype.h"
#include "i_glob.h"
#include "i_input.h"
#include "i_joystick.h"
#include "m_config.h"

/* i_input.h */
float mouse_acceleration = 2.0f;
int mouse_threshold = 10;
float mouse_acceleration_y = 1.0f;
int mouse_threshold_y = 0;
int mouse_y_invert = 0;
int novert = 0;
int runcentering = 0;
int vanilla_keyboard_mapping = 0;     /* savegame names use the typed character */

double I_AccelerateMouse(int val) { return val; }
double I_AccelerateMouseY(int val) { return val; }
void I_ReadMouse(void) { }
void I_ReadMouseUncapped(void) { }
void I_StartTextInput(int x1, int y1, int x2, int y2) { (void)x1; (void)y1; (void)x2; (void)y2; }
void I_StopTextInput(void) { }
void I_HandleKeyboardEvent(SDL_Event *e) { (void)e; }
void I_HandleMouseEvent(SDL_Event *e) { (void)e; }

void I_BindInputVariables(void)
{
    M_BindFloatVariable("mouse_acceleration",   &mouse_acceleration);
    M_BindIntVariable("mouse_threshold",        &mouse_threshold);
    M_BindFloatVariable("mouse_acceleration_y", &mouse_acceleration_y);
    M_BindIntVariable("mouse_threshold_y",      &mouse_threshold_y);
    M_BindIntVariable("mouse_y_invert",         &mouse_y_invert);
    M_BindIntVariable("novert",                 &novert);
    M_BindIntVariable("vanilla_keyboard_mapping", &vanilla_keyboard_mapping);
}
void I_BindStrifeInputVariables(void) { }

/* i_joystick.h: i_pin.c posts the pad's axes as ev_joystick */
int use_analog = 1;
int joystick_turn_sensitivity = 10;
int joystick_move_sensitivity = 10;
int joystick_look_sensitivity = 10;
void I_InitJoystick(void) { }
void I_ShutdownJoystick(void) { }
void I_UpdateJoystick(void) { }
void I_BindJoystickVariables(void)
{
    M_BindIntVariable("use_analog", &use_analog);
    M_BindIntVariable("joystick_turn_sensitivity", &joystick_turn_sensitivity);
    M_BindIntVariable("joystick_move_sensitivity", &joystick_move_sensitivity);
    M_BindIntVariable("joystick_look_sensitivity", &joystick_look_sensitivity);
}

/* i_glob.h: no folder listing */
glob_t *I_StartGlob(const char *directory, const char *glob, int flags) { (void)directory; (void)glob; (void)flags; return NULL; }
glob_t *I_StartMultiGlob(const char *directory, int flags, const char *glob, ...) { (void)directory; (void)flags; (void)glob; return NULL; }
void I_EndGlob(glob_t *glob) { (void)glob; }
const char *I_NextGlob(glob_t *glob) { (void)glob; return NULL; }

/* ENDOOM is not shown */
void I_Endoom(byte *data) { (void)data; }

/* No external server or network transport. */
#include "net_client.h"
#include "net_defs.h"
#include "net_io.h"
#include "net_loop.h"
#include "net_query.h"
#include "net_sdl.h"
#include "net_server.h"

boolean net_client_connected = false;
boolean drone = false;
char *net_client_reject_reason = NULL;
net_waitdata_t net_client_wait_data;
net_module_t net_sdl_module, net_loop_server_module, net_loop_client_module;

void NET_Init(void) { }
void NET_BindVariables(void) { }
void NET_QueryAddress(const char *addr) { (void)addr; }
void NET_MasterQuery(void) { }
void NET_LANQuery(void) { }
void NET_DedicatedServer(void) { }
void NET_WaitForLaunch(void) { }
void NET_SV_Shutdown(void) { }
void NET_SV_Run(void) { }
void NET_SV_RegisterWithMaster(void) { }
void NET_SV_Init(void) { }
void NET_SV_AddModule(net_module_t *module) { (void)module; }
void NET_ReleaseAddress(net_addr_t *addr) { (void)addr; }
void NET_ReferenceAddress(net_addr_t *addr) { (void)addr; }
net_addr_t *NET_FindLANServer(void) { return NULL; }
boolean NET_CL_Connect(net_addr_t *addr, net_connect_data_t *data) { (void)addr; (void)data; return false; }
char *NET_AddrToString(net_addr_t *addr) { (void)addr; return "none"; }
