/*
in_pi.c - Quake input driver for the Pi 400: keys arrive as key events
(Sys_SendKeyEvents in sys_pi.c, from pin_glue.c), mouse motion here
(mouse look), mouse buttons and the wheel as K_MOUSE / K_MWHEEL keys.
Based on id Software's in_null.c (GPL-2.0, Copyright (C) 1996-1997 Id
Software, Inc.).

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.
*/

#include "quakedef.h"

#include "pi_platform.h"

/* ---- mouse (agent F): relative deltas from the OS, raw and linear (no
   acceleration). sensitivity scales them; m_yaw / m_pitch turn them into
   degrees; +mlook is on by default (as in modern source ports); +strafe and
   lookstrafe behave as in id's drivers. Menus and the console ignore motion. */
static void IN_MouseDefaults_f(void)
{
	/* Bind the mouse only where the player hasn't: unbound keys, or id's
	   stock default.cfg bindings (MOUSE2 +forward, MOUSE3 +mlook). */
	static const struct { int key; char *bind; const char *stock; } d[] = {
		{ K_MOUSE1, "+attack", 0 }, { K_MOUSE2, "+jump", "+forward" },
		{ K_MOUSE3, "+forward", "+mlook" },
		{ K_MWHEELUP, "impulse 10", 0 }, { K_MWHEELDOWN, "impulse 12", 0 } };
	int i;
	for (i = 0; i < (int)(sizeof d / sizeof d[0]); i++) {
		const char *b = keybindings[d[i].key];
		if (!b || !b[0] || (d[i].stock && !Q_strcmp((char *)b, (char *)d[i].stock)))
			Key_SetBinding(d[i].key, d[i].bind);
	}
	if (!(in_mlook.state & 1))
		Cbuf_AddText("+mlook\n");
}

static void mouse_init(void)
{
	Cmd_AddCommand("in_mouse_defaults", IN_MouseDefaults_f);
	Cbuf_AddText("in_mouse_defaults\n");   /* runs after quake.rc (default.cfg, config.cfg) */
}

static void mouse_move(usercmd_t *cmd)
{
	int dx = 0, dy = 0;
	float mx, my;
	if (!plat_mouse(&dx, &dy) || key_dest != key_game)
		return;
	mx = dx * sensitivity.value;
	my = dy * sensitivity.value;
	if ((in_strafe.state & 1) || (lookstrafe.value && (in_mlook.state & 1)))
		cmd->sidemove += m_side.value * mx;
	else
		cl.viewangles[YAW] -= m_yaw.value * mx;
	if (in_mlook.state & 1)
		V_StopPitchDrift();
	if ((in_mlook.state & 1) && !(in_strafe.state & 1)) {
		cl.viewangles[PITCH] += m_pitch.value * my;
		if (cl.viewangles[PITCH] > 80) cl.viewangles[PITCH] = 80;
		if (cl.viewangles[PITCH] < -70) cl.viewangles[PITCH] = -70;
	} else if ((in_strafe.state & 1) && noclip_anglehack)
		cmd->upmove -= m_forward.value * my;
	else
		cmd->forwardmove -= m_forward.value * my;
}

void IN_Init(void) { mouse_init(); }
void IN_Shutdown(void) { }
void IN_Commands(void) { }
void IN_Move(usercmd_t *cmd) { mouse_move(cmd); }
