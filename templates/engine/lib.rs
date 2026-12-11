// {title} - a Pinstant ENGINE in Rust (runs games of the formats in pin.json
// "provides"; see docs/making-an-engine.md). Build: pin build.
//
// The dashboard never shows an engine as a game: the player starts a game
// whose manifest says "requires": {"format": ...}, and the kernel starts the
// default engine for that format with the game's files (read-only) and the
// game's save folder (read-write). This template shows the launch info,
// keeps a tiny "machine state" (a counter) and offers save states, options
// and a reset in its own tab of the system overlay (Home key).
#![no_std]

extern crate alloc;

use alloc::vec::Vec;
use pinstant::engine::{self, state};
use pinstant::fb::Framebuffer;
use pinstant::input::{self, Key};
use pinstant::overlay::{self, Event, Item, SlotAction};
use pinstant::{fb_print, rgb, save};

const IT_STATES: u32 = 1;
const IT_SHOWINFO: u32 = 2;
const IT_SPEED: u32 = 3;
const IT_RESET: u32 = 4;
const IT_ABOUT: u32 = 5;
const SLOTS: i32 = 4;
const THUMB_W: u32 = 160;
const THUMB_H: u32 = 90;

/// What a save state holds.
#[derive(Clone, Copy)]
struct Machine {
    frame: u32,
    speed: u32,
}

const MAGIC: u32 = 0x454E_4731;

impl Machine {
    fn to_bytes(self) -> [u8; 12] {
        let mut b = [0u8; 12];
        b[0..4].copy_from_slice(&MAGIC.to_le_bytes());
        b[4..8].copy_from_slice(&self.frame.to_le_bytes());
        b[8..12].copy_from_slice(&self.speed.to_le_bytes());
        b
    }
    fn from_bytes(b: &[u8]) -> Option<Machine> {
        let w = |i: usize| u32::from_le_bytes([b[i], b[i + 1], b[i + 2], b[i + 3]]);
        if b.len() != 12 || w(0) != MAGIC {
            return None;
        }
        Some(Machine { frame: w(4), speed: w(8) })
    }
    /// A real engine downsizes its screen.
    fn thumb(&self) -> Vec<u32> {
        let mut px = Vec::with_capacity((THUMB_W * THUMB_H) as usize);
        for _y in 0..THUMB_H {
            for x in 0..THUMB_W {
                let on = (self.frame.wrapping_add(x) & 63) < 32;
                px.push(if on { 0xFF30_60C0 } else { 0xFF10_2040 });
            }
        }
        px
    }
}

fn refresh_slots(slots: &mut Item) {
    let lines: Vec<&str> = (0..SLOTS).map(|s| if state::exists(s) { "Saved" } else { "" }).collect();
    slots.set_lines(&lines);
}

fn publish_tab(items: &mut [Item]) {
    refresh_slots(&mut items[0]);
    let _ = overlay::set("{title}", items);
    for s in 0..SLOTS {
        let _ = state::show_thumb(IT_STATES, s);
    }
}

fn handle_overlay(items: &mut [Item], m: &mut Machine, show_info: &mut bool) {
    while let Some(ev) = overlay::next_event() {
        match ev {
            Event::Activate { id: IT_STATES, slot, action } => {
                let slot = slot as i32;
                match action {
                    Some(SlotAction::Save) => {
                        let px = m.thumb();
                        let thumb = state::Thumb { pixels: &px, width: THUMB_W, height: THUMB_H };
                        let _ = state::write(slot, &m.to_bytes(), Some(thumb));
                    }
                    Some(SlotAction::Load) => {
                        if let Some(s) = state::load(slot).ok().and_then(|b| Machine::from_bytes(&b)) {
                            *m = s;
                        }
                    }
                    Some(SlotAction::Delete) => {
                        let _ = state::delete(slot);
                    }
                    None => {}
                }
                refresh_slots(&mut items[0]);
                let _ = overlay::update(&items[0]);
                let _ = state::show_thumb(IT_STATES, slot);
            }
            Event::Change { id: IT_SHOWINFO, value } => {
                items[1].value = value;
                *show_info = value != 0;
            }
            Event::Change { id: IT_SPEED, value } => {
                items[2].value = value;
                m.speed = value as u32;
            }
            Event::Activate { id: IT_RESET, .. } => m.frame = 0,
            _ => {}
        }
    }
}

fn game() -> i32 {
    let mut fb = Framebuffer::new(640, 360).expect("no framebuffer");

    let launch = engine::launch();
    let rom = launch.map(|l| save::load_game_file(l.main_content()));
    let title = launch.and_then(|l| l.manifest_str("title")).unwrap_or_default();

    // battery save: the game's own save folder, synced per game
    let mut m = Machine { frame: 0, speed: 0 };
    if launch.is_some() {
        if let Some(s) = save::load("battery.sav").ok().and_then(|b| Machine::from_bytes(&b)) {
            m = s;
        }
    }

    let mut show_info = true;
    let mut items = [
        Item::slots(IT_STATES, "Save states", SLOTS),
        Item::toggle(IT_SHOWINFO, "Show info", true),
        Item::choice(IT_SPEED, "Speed", &["Normal", "Fast"], 0),
        Item::button(IT_RESET, "Reset").confirm().resumes(),
        Item::info(IT_ABOUT, "Engine", "{title}"),
    ];
    publish_tab(&mut items);

    let (info, dim) = (rgb(200, 220, 255), rgb(150, 160, 190));
    while !input::quit_requested() {
        input::update();
        handle_overlay(&mut items, &mut m, &mut show_info);
        if input::pressed(Key::ESCAPE) {
            break;
        }
        if !input::paused() {
            m.frame = m.frame.wrapping_add(if m.speed != 0 { 2 } else { 1 }); // "run the machine"
        }

        fb.clear(rgb(16, 24, 48));
        fb.text(16, 16, 2, rgb(255, 255, 255), "{title}");
        match launch {
            None => {
                fb.text(16, 60, 1, rgb(255, 200, 40), "This is an engine. Start a game for it from the dashboard.");
            }
            Some(l) if show_info => {
                fb_print!(fb, 16, 60, 1, info, "game    {} ({})", title, l.game_id());
                fb_print!(fb, 16, 76, 1, info, "format  {}", l.format());
                match &rom {
                    Some(Ok(r)) => fb_print!(fb, 16, 92, 1, info, "content {} ({} bytes)", l.main_content(), r.len()),
                    _ => fb_print!(fb, 16, 92, 1, info, "content {} (0 bytes, NOT FOUND)", l.main_content()),
                };
                fb_print!(fb, 16, 108, 1, info, "frame   {}", m.frame);
                fb.text(16, 140, 1, dim, "Home: save states and options. Esc: quit.");
            }
            Some(_) => {}
        }
        fb.rect((m.frame % 600) as i32, 300, 40, 20, rgb(255, 200, 40));
        fb.present();
    }
    if launch.is_some() {
        let _ = save::write("battery.sav", &m.to_bytes()); // engines own their saves
    }
    0
}

pinstant::main!(game);
