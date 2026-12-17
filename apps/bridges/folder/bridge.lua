-- SPDX-License-Identifier: MIT
-- Copyright (c) 2026 The Pinstant SDK authors
--
-- Folder bridge: the game files in one approved folder, shown as a store.
-- No network. See docs/store-bridge.md.

local FOLDER = "games"          -- the folder name declared in bridge.json
local PAGE = 50

-- file extension -> engine format, and the section it is listed under
local FORMAT = {
  nes = "nes", sfc = "snes", smc = "snes", md = "megadrive", gen = "megadrive",
  gb = "gb", gbc = "gbc", cgb = "gbc", gba = "gba", sms = "mastersystem", gg = "gamegear",
  sg = "sg1000", pce = "pce", lnx = "lynx", lyx = "lynx", ngp = "ngpc", ngc = "ngpc", npc = "ngpc",
  ["32x"] = "32x", a26 = "atari2600", sb3 = "scratch3", sb2 = "scratch3",
}
local SECTION = {
  nes = "NES", snes = "Super NES", megadrive = "Mega Drive", gb = "Game Boy", gbc = "Game Boy Color",
  gba = "Game Boy Advance", mastersystem = "Master System", gamegear = "Game Gear", sg1000 = "SG-1000",
  pce = "PC Engine", lynx = "Lynx", ngpc = "Neo Geo Pocket", ["32x"] = "32X", atari2600 = "Atari 2600", scratch3 = "Scratch",
}
local ORDER = { "nes", "snes", "megadrive", "gb", "gbc", "gba", "mastersystem", "gamegear", "sg1000",
                "pce", "lynx", "ngpc", "32x", "atari2600", "scratch3" }

-- A stable id for a file name: a readable part plus a short hash, so two
-- long names that start the same way stay different.
local function item_id(name, stem)
  local slug = util.slug(stem):sub(1, 26)
  if slug == "" then slug = "file" end
  return slug .. "-" .. util.sha256(name):sub(1, 6)
end

local function scan()
  local list, err = files.list(FOLDER)
  if not list then error("the folder cannot be read: " .. tostring(err)) end
  local items = {}
  for _, f in ipairs(list) do
    local fmt = not f.dir and FORMAT[f.ext]
    if fmt then
      items[#items + 1] = {
        id = item_id(f.name, f.stem),
        title = f.stem,
        format = fmt,
        section = SECTION[fmt],
        size = f.size,
        -- the file's time is its version: a changed file is an update
        version = f.mtime > 0 and f.mtime or 1,
        version_name = f.mtime > 0 and tostring(f.mtime) or "1",
        description = "From your folder: " .. f.name,
        file = f.name, ext = f.ext,
      }
    end
  end
  table.sort(items, function(a, b) return a.title:lower() < b.title:lower() end)
  return items
end

function info()
  local seen, sections = {}, {}
  for _, it in ipairs(scan()) do seen[it.format] = true end
  for _, fmt in ipairs(ORDER) do
    if seen[fmt] then sections[#sections + 1] = SECTION[fmt] end
  end
  return { name = "Game files folder", description = "Game files in the folder you chose.",
           sections = sections, page_size = PAGE }
end

function list(q)
  local want = q.query and q.query:lower()
  local items = {}
  for _, it in ipairs(scan()) do
    if (not want or it.title:lower():find(want, 1, true))
       and (not q.section or it.section == q.section) then
      items[#items + 1] = it
    end
  end
  local page, first = {}, (q.page - 1) * PAGE
  for i = first + 1, math.min(first + PAGE, #items) do page[#page + 1] = items[i] end
  return { items = page, pages = math.max(1, math.ceil(#items / PAGE)), total = #items }
end

function detail(id)
  for _, it in ipairs(scan()) do
    if it.id == id then return it end
  end
end

function fetch(id, pkg)
  local it = detail(id)
  if not it then error("no such file any more") end
  assert(pkg:add_file("content/" .. it.id .. "." .. it.ext, FOLDER, it.file))
end
