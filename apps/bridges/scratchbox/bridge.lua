-- SPDX-License-Identifier: MIT
-- Copyright (c) 2026 The Pinstant SDK authors
--
-- ScratchBox bridge: projects from ScratchBox (https://scratchbox.dev), the
-- project site for Scratch Everywhere!, shown as a store for the Scratch
-- engine (format "scratch3": a .sb3 project). See docs/store-bridge.md.
--
-- API (checked 2026-12-11, open source: github.com/ScratchBox-SE/ScratchBox):
--   GET /api/projects?sort=trending|likes|&p=&ps=&tags=a,b   [{id, name, description}]
--   GET /api/search?q=&p=&ps=&sort=&tags=                     the same, by text
--   GET /api/project/<id>              {id, name, description, user, fileType,
--                                       lastUpdated, tags, likes, ...}
--   GET /api/project/<id>/download     the project file
--   GET /api/project/<id>/assets       {"16x9": bool, "4x3": bool, "1x1": bool}
--   GET /api/project/<id>/assets/<ratio>   artwork (PNG)
-- A list asks for one more row than it shows; getting it means another page.
--
-- Terms (scratchbox.dev/terms, 2026-12-06; /rules): uploaders keep their
-- rights and let ScratchBox distribute public projects "through the site and
-- its API" so that people can "view, play, and download" them; "the API is
-- free to use for everyone". There is no per-project licence, so items carry
-- none: each shows its author, a link to its ScratchBox page and that note.
--
-- Tags: ScratchBox projects can be tagged by how they play. "cursor" (needs a
-- pointer), "dual-screen" (made for two screens), "light" / "balanced" /
-- "heavy" (how hard they work the device).

local SITE = "https://scratchbox.dev"
local API = SITE .. "/api"
local PER_PAGE = 20

local TAG_NAME = {
  cursor = "Needs a pointer", ["dual-screen"] = "Two screens",
  light = "Light", balanced = "Balanced", heavy = "Heavy",
}

-- section -> how to list it
local SECTION = {
  Trending = { sort = "trending" },
  Newest = { sort = "" },
  ["Most liked"] = { sort = "likes" },
  ["Without a pointer"] = { sort = "trending", no_cursor = true },
  ["Pointer games"] = { sort = "trending", tags = "cursor" },
}
local ORDER = { "Trending", "Newest", "Most liked", "Without a pointer", "Pointer games" }

local function get(url, max)
  local r, err = http.get(url, max and { max = max } or nil)
  if not r then error("ScratchBox cannot be reached: " .. tostring(err)) end
  if r.status == 429 then error("ScratchBox asked to slow down. Try again in a few minutes.") end
  return r
end

local function get_json(url)
  local r = get(url)
  if r.status == 404 then return nil end
  if r.status ~= 200 then error("ScratchBox answered HTTP " .. r.status) end
  local data, jerr = json.decode(r.body)
  if data == nil then error("ScratchBox sent something unexpected: " .. tostring(jerr)) end
  return data
end

local function cached_json(key, url, max_age)
  local hit = cache.get(key, max_age)
  local v = hit and json.decode(hit)
  if v ~= nil then return v end
  v = get_json(url)
  if v ~= nil then cache.put(key, json.encode(v)) end
  return v
end

-- Project ids are mixed-case letters and digits; item ids may only have
-- a-z, 0-9 and '-', so the id is the project id in hex.
local function hex(s) return (s:gsub(".", function(c) return string.format("%02x", c:byte()) end)) end
local function unhex(h) return (h:gsub("%x%x", function(x) return string.char(tonumber(x, 16)) end)) end
local function valid_pid(p) return type(p) == "string" and p:match("^[%w_-]+$") and #p <= 20 end

local function to_id(pid)
  return "sb-" .. hex(pid)        -- not the name: a renamed project stays the same item
end
local function from_id(id)
  local h = id:match("^sb%-(%x+)$")
  local pid = h and #h % 2 == 0 and unhex(h)
  return valid_pid(pid) and pid or nil
end

-- ids of projects with a tag (the whole catalogue is small: a few hundred)
local function tagged(tag)
  local key = "tag:" .. tag
  local set = {}
  local list = cached_json(key, API .. "/projects?ps=500&tags=" .. tag, 30 * 60) or {}
  for _, p in ipairs(list) do if type(p) == "table" and p.id then set[p.id] = true end end
  return set
end

local function art_of(pid)
  local a = cached_json("assets:" .. pid, API .. "/project/" .. pid .. "/assets", 24 * 3600)
  if type(a) ~= "table" then return nil end
  local base = API .. "/project/" .. pid .. "/assets/"
  local wide = a["16x9"] and base .. "16x9" or (a["4x3"] and base .. "4x3") or nil
  local square = a["1x1"] and base .. "1x1" or (a["4x3"] and base .. "4x3") or wide
  if not wide and not square then return nil end
  return { icon = square, card = wide or square, hero = a["16x9"] and base .. "16x9" or nil }
end

local function version_of(p)
  local y, m, d, h, mi = tostring(p.lastUpdated or p.createdAt or ""):match("^(%d%d%d%d)-(%d%d)-(%d%d)T(%d%d):(%d%d)")
  if not y then return 1 end
  -- minutes since 1970 (a 32-bit integer that grows with every edit)
  y, m = tonumber(y), tonumber(m)
  if m <= 2 then y = y - 1 end
  local era = y // 400
  local yoe = y - era * 400
  local doy = (153 * (m + (m > 2 and -3 or 9)) + 2) // 5 + tonumber(d) - 1
  local days = era * 146097 + yoe * 365 + yoe // 4 - yoe // 100 + doy - 719468
  return days * 1440 + tonumber(h) * 60 + tonumber(mi)
end

local function tags_of(list)
  local t = {}
  for _, v in ipairs(type(list) == "table" and list or {}) do
    if TAG_NAME[v] then t[#t + 1] = TAG_NAME[v] end
  end
  return t
end

-- A row from a list -> a store item (cursor: the set of pointer projects).
local function short_item(p, cursor, section)
  local it = {
    id = to_id(p.id), title = p.name, format = "scratch3", section = section,
    description = (type(p.description) == "string" and p.description ~= "") and p.description or nil,
    tags = cursor[p.id] and { TAG_NAME.cursor } or {},
  }
  it.art = art_of(p.id)
  return it
end

local function project(pid)
  return cached_json("project:" .. pid, API .. "/project/" .. pid, 15 * 60)
end

local function full_item(p)
  local pid = p.id
  local page = SITE .. "/project/" .. pid
  local it = {
    id = to_id(pid), title = p.name, format = "scratch3", version = version_of(p),
    version_name = tostring(p.lastUpdated or ""):sub(1, 10), creator = p.user, section = "ScratchBox",
    tags = tags_of(p.tags), art = art_of(pid), home = page,
  }
  local notes = {}
  if type(p.description) == "string" and p.description ~= "" then notes[#notes + 1] = p.description end
  notes[#notes + 1] = "By " .. tostring(p.user) .. ", from ScratchBox (scratchbox.dev/project/" .. pid .. ")."
  local tagset = {}
  for _, v in ipairs(type(p.tags) == "table" and p.tags or {}) do tagset[v] = true end
  if tagset.cursor then
    notes[#notes + 1] = "This project is played with a pointer: use a mouse or an air mouse, or turn on \"Right stick moves the mouse\" in the Scratch engine's settings."
  end
  if tagset["dual-screen"] then notes[#notes + 1] = "It was made for a device with two screens." end
  if p.fileType ~= "sb3" then
    notes[#notes + 1] = "This project is a ." .. tostring(p.fileType) .. " file, which the Scratch engine cannot play, so it cannot be installed."
  end
  it.description = table.concat(notes, "\n\n")
  it.license_note = "The author keeps the rights to this project. It is shared on ScratchBox, whose terms let people view, play and download public projects through the site and its API; no other licence is stated."
  it.links = {
    { type = "website", url = page, label = "ScratchBox page" },
    { type = "author", url = SITE .. "/user/" .. util.urlencode(tostring(p.user)), label = tostring(p.user) },
    { type = "license", url = SITE .. "/terms", label = "ScratchBox terms" },
  }
  return it
end

function info()
  return {
    name = "ScratchBox",
    description = "Scratch projects from ScratchBox, the Scratch Everywhere! project site.",
    home = SITE,
    sections = ORDER,
    page_size = PER_PAGE,
  }
end

function list(q)
  local name = SECTION[q.section or ""] and q.section or "Trending"
  local sec = SECTION[name]
  local cursor = tagged("cursor")
  local rows, more
  if sec.no_cursor then
    -- the API filters by tags present only: read the catalogue once, drop pointer projects
    local all = cached_json("all:trending", API .. "/projects?sort=trending&ps=500", 15 * 60) or {}
    local keep = {}
    local want = q.query and q.query ~= "" and q.query:lower()
    for _, p in ipairs(all) do
      if type(p) == "table" and valid_pid(p.id) and not cursor[p.id]
         and (not want or tostring(p.name):lower():find(want, 1, true)) then
        keep[#keep + 1] = p
      end
    end
    local first = (q.page - 1) * PER_PAGE
    rows = {}
    for i = first + 1, math.min(first + PER_PAGE, #keep) do rows[#rows + 1] = keep[i] end
    local items = {}
    for _, p in ipairs(rows) do items[#items + 1] = short_item(p, cursor, name) end
    return { items = items, pages = math.max(1, math.ceil(#keep / PER_PAGE)), total = #keep }
  end
  local url
  if q.query and q.query ~= "" then
    url = API .. "/search?q=" .. util.urlencode(q.query:gsub("%c", " "):sub(1, 100)) ..
          (sec.sort ~= "trending" and sec.sort ~= "" and ("&sort=" .. sec.sort) or "")
  else
    url = API .. "/projects?sort=" .. sec.sort
  end
  if sec.tags then url = url .. "&tags=" .. sec.tags end
  url = url .. "&p=" .. q.page .. "&ps=" .. (PER_PAGE + 1)
  local data = cached_json("list:" .. url, url, 15 * 60) or {}
  local items = {}
  for i, p in ipairs(data) do
    if i > PER_PAGE then more = true break end
    if type(p) == "table" and valid_pid(p.id) and type(p.name) == "string" then
      items[#items + 1] = short_item(p, cursor, name)
    end
  end
  local pages = more and q.page + 1 or q.page
  return { items = items, pages = pages, total = (pages - 1) * PER_PAGE + #items }
end

function detail(id)
  local pid = from_id(id)
  if not pid then return nil end
  local p = project(pid)
  if type(p) ~= "table" or p.private or p.id ~= pid or to_id(pid) ~= id then return nil end
  return full_item(p)
end

function fetch(id, pkg)
  local pid = from_id(id)
  local p = pid and project(pid)
  if type(p) ~= "table" or p.private then error("this project is not available") end
  if p.fileType ~= "sb3" then error("this project is not a .sb3 file") end
  local name = util.slug(p.name, 40)
  if name == "" then name = "project" end
  local ok, err = pkg:add_url("content/" .. name .. ".sb3", API .. "/project/" .. pid .. "/download")
  if not ok then error("the project could not be fetched: " .. tostring(err)) end
end
