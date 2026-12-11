-- SPDX-License-Identifier: MIT
-- Copyright (c) 2026 The Pinstant SDK authors
--
-- Homebrew Hub bridge: the gbdev community's homebrew archive
-- (https://hh.gbdev.io) shown as a store. See docs/store-bridge.md.
--
-- API (checked 2026-12-09): GET /api/search?platform=&title=&page= gives
-- { results, page_total, entries = { ... } }, ten entries a page;
-- GET /api/entry/<slug>.json gives one entry. An entry's files are at
-- /static/<basepath>/entries/<slug>/<filename>. Sizes are not in the
-- catalogue: a HEAD of the file gives them (kept in the cache).

local API   = "https://hh3.gbdev.io/api"
local FILES = "https://hh3.gbdev.io/static"

local SECTION  = { GB = "Game Boy", GBC = "Game Boy Color", GBA = "Game Boy Advance", NES = "NES" }
local PLATFORM = { ["Game Boy"] = "GB", ["Game Boy Color"] = "GBC", ["Game Boy Advance"] = "GBA", NES = "NES" }
local FORMAT   = { gb = "gb", gbc = "gbc", cgb = "gbc", gba = "gba", nes = "nes" }   -- by file extension

-- Homebrew Hub slugs use a-z, 0-9, '-' and '_'. Item ids cannot have '_',
-- so it is written as '--' (and read back in detail()).
local function to_id(slug)
  if not slug:match("^[a-z0-9][a-z0-9_-]*$") then return nil end
  local id = slug:gsub("_", "--")
  return #id <= 52 and id or nil
end

-- The file to deliver: the entry's default playable file, else the first
-- playable one, of a format an engine exists for.
local function pick_file(e)
  local first
  for _, f in ipairs(e.files or {}) do
    local ext = type(f.filename) == "string" and f.filename:match("%.([%w]+)$")
    ext = ext and ext:lower()
    if f.playable and FORMAT[ext] then
      if f.default then return f, ext end
      first = first or { f, ext }
    end
  end
  if first then return first[1], first[2] end
end

local function developer(e)
  local d = e.developer
  if type(d) == "string" then return d end
  if type(d) == "table" then
    if d.name then return d.name end
    local first = d[1]
    if type(first) == "string" then return first end
    if type(first) == "table" then return first.name end
  end
end

-- "2026-11-11" -> 20261111: a version number that grows when the file changes.
local function version_of(e, f)
  local date = f.date or e.date or e.firstadded_date
  local y, m, d = tostring(date or ""):match("^(%d%d%d%d)-(%d%d)-(%d%d)")
  return y and tonumber(y .. m .. d) or 1
end

local function file_url(e, name)
  local parts = {}
  for seg in name:gmatch("[^/]+") do parts[#parts + 1] = util.urlencode(seg) end
  return FILES .. "/" .. e.basepath .. "/entries/" .. e.slug .. "/" .. table.concat(parts, "/")
end

-- The file's size: Homebrew Hub's catalogue has none, so ask the file
-- server (HEAD, no download) and keep the answer. With ask = false only a
-- size already known is used.
local function file_size(url, version, ask)
  local key = "size:" .. version .. ":" .. url
  local hit = tonumber(cache.get(key) or "")
  if hit or not ask or not http.head then return hit end      -- (consoles before http.head: no size)
  local r = http.head(url)
  local n = r and r.status == 200 and tonumber(r.size) or nil
  if n and n > 0 then cache.put(key, tostring(math.floor(n))) return n end
end

-- One Homebrew Hub entry -> one store item (nil when it has no file an
-- engine can play).
local function item(e, ask_size)
  if type(e) ~= "table" or type(e.slug) ~= "string" or type(e.basepath) ~= "string" then return nil end
  local id = to_id(e.slug)
  local f, ext = pick_file(e)
  if not id or not f then return nil end
  local shot = type(e.screenshots) == "table" and type(e.screenshots[1]) == "string" and file_url(e, e.screenshots[1]) or nil
  return {
    id = id,
    title = e.title or e.slug,
    format = FORMAT[ext],
    section = SECTION[e.platform],
    version = version_of(e, f),
    size = file_size(file_url(e, f.filename), version_of(e, f), ask_size),
    version_name = f.version and tostring(f.version) or nil,
    creator = developer(e),
    license = e.gameLicense or e.license,      -- shown when the entry states one
    description = e.description,
    tags = e.tags,
    home = "https://hh.gbdev.io/game/" .. e.slug,
    art = shot and { icon = shot, card = shot } or nil,
  }
end

local function get_json(url)
  local r, err = http.get(url)
  if not r then error("Homebrew Hub cannot be reached: " .. tostring(err)) end
  if r.status == 404 then return nil end
  if r.status ~= 200 then error("Homebrew Hub answered HTTP " .. r.status) end
  local data, jerr = json.decode(r.body)
  if not data then error("Homebrew Hub sent something unexpected: " .. tostring(jerr)) end
  return data
end

local function entry(id)
  local e = get_json(API .. "/entry/" .. id .. ".json")
  if not e and id:find("--", 1, true) then
    e = get_json(API .. "/entry/" .. id:gsub("%-%-", "_") .. ".json")
  end
  return e
end

function info()
  return {
    name = "Homebrew Hub",
    description = "Homebrew for Game Boy, Game Boy Color, Game Boy Advance and NES, from hh.gbdev.io.",
    home = "https://hh.gbdev.io",
    sections = { "Game Boy", "Game Boy Color", "Game Boy Advance", "NES" },
    page_size = 10,
  }
end

function list(q)
  local url = API .. "/search?page=" .. q.page
  if q.section and PLATFORM[q.section] then url = url .. "&platform=" .. PLATFORM[q.section] end
  if q.query then url = url .. "&title=" .. util.urlencode(q.query) end
  local data = get_json(url)
  local items = {}
  for _, e in ipairs(data and data.entries or {}) do
    items[#items + 1] = item(e, true)        -- entries without a playable file are left out
  end
  return { items = items, pages = data and data.page_total or 1, total = data and data.results or 0 }
end

function detail(id)
  local e = entry(id)
  return e and item(e, true)
end

function fetch(id, pkg)
  local e = entry(id)
  local f, ext = pick_file(e or {})
  if not f then error("this entry has no playable file") end
  local ok, err = pkg:add_url("content/" .. util.slug(id, 40) .. "." .. ext, file_url(e, f.filename))
  if not ok then error("the file could not be fetched: " .. tostring(err)) end
end
