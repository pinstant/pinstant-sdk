-- SPDX-License-Identifier: MIT
-- Copyright (c) 2026 The Pinstant SDK authors
--
-- PICO-8 carts on GitHub: open-source PICO-8 games shown as a store, for the
-- PICO-8 engine (format "pico8": a .p8 or .p8.png cart). See
-- docs/store-bridge.md.
--
-- Source (checked 2026-12-11): the GitHub REST API, no account.
--   GET /search/repositories?q=topic:pico-8 language:lua fork:false&sort=&page=
--       the catalogue; 10 searches a minute per address, 1,000 results at most
--   GET /repositories/<id>                     one repository (60 an hour)
--   GET /repos/<owner>/<repo>/git/trees/<branch>?recursive=1   its files
--   raw.githubusercontent.com/<owner>/<repo>/<branch>/<path>   a file itself
-- GitHub's terms allow collecting information through the API (it is not
-- "scraping" in their acceptable-use policy) within its rate limits.
--
-- Only repositories whose licence GitHub identifies as one of OPEN below are
-- listed: the licence must clearly allow passing the cart on. Each item
-- carries its attribution: title, author, licence, copyright line, a link to
-- the repository and the licence text.

local API = "https://api.github.com"
local RAW = "https://raw.githubusercontent.com"
local QUERY = "topic:pico-8 language:lua fork:false"
local PER_PAGE = 30

-- SPDX ids as GitHub reports them. Open licences that allow redistribution.
local OPEN = {}
for _, k in ipairs({ "MIT", "MIT-0", "Apache-2.0", "GPL-2.0", "GPL-3.0", "LGPL-2.1", "LGPL-3.0", "AGPL-3.0",
                     "MPL-2.0", "BSD-2-Clause", "BSD-3-Clause", "BSD-3-Clause-Clear", "0BSD", "Zlib", "Unlicense",
                     "CC0-1.0", "CC-BY-4.0", "CC-BY-SA-4.0", "ISC", "WTFPL", "Artistic-2.0", "BSL-1.0", "EUPL-1.2" }) do
  OPEN[k] = true
end

-- Sections: "Games" asks for the game topic too (the pico-8 topic also has
-- tools and libraries); the others list every pico-8 Lua repository.
local SECTION = {
  Games = { extra = " topic:game", sort = "stars" },
  ["Everything"] = { extra = "", sort = "stars" },
  ["Recently updated"] = { extra = "", sort = "updated" },
}
local SKIP_TAGS = { ["pico-8"] = true, pico8 = true, lua = true, game = true, ["pico-8-game"] = true, ["pico8-game"] = true }

local function https(u) return type(u) == "string" and u:match("^https://[%w%.%-]+") and u or nil end

local function get(url, max)
  local r, err = http.get(url, max and { max = max } or nil)
  if not r then error("GitHub cannot be reached: " .. tostring(err)) end
  if (r.status == 403 or r.status == 429) and tostring(r.body):lower():find("rate limit", 1, true) then
    error("GitHub's limit for requests without an account was reached. Try again in a few minutes.")
  end
  return r
end

local function get_json(url)
  local r = get(url)
  if r.status == 404 or r.status == 451 then return nil end
  if r.status ~= 200 then error("GitHub answered HTTP " .. r.status) end
  local data, jerr = json.decode(r.body)
  if not data then error("GitHub sent something unexpected: " .. tostring(jerr)) end
  return data
end

-- The parts of a repository the bridge uses (also what it caches).
local function norm(r)
  if type(r) ~= "table" or type(r.id) ~= "number" or type(r.name) ~= "string" or type(r.full_name) ~= "string" then return nil end
  local owner = type(r.owner) == "table" and r.owner or {}
  return {
    id = math.tointeger(r.id) or r.id, name = r.name, full_name = r.full_name,
    login = owner.login or r.full_name:match("^[^/]+"),
    avatar = https(owner.avatar_url),
    html_url = https(r.html_url) or ("https://github.com/" .. r.full_name),
    description = type(r.description) == "string" and r.description or nil,
    spdx = type(r.license) == "table" and r.license.spdx_id or nil,
    pushed_at = r.pushed_at, topics = r.topics, branch = r.default_branch or "main",
    homepage = https(r.homepage), has_issues = r.has_issues and true or false,
  }
end

local function to_id(n)
  local s = util.slug(n.name, 38)
  if s == "" then s = "repo" end
  return s .. "-" .. string.format("%d", n.id)
end

local function version_of(n)
  local y, m, d = tostring(n.pushed_at or ""):match("^(%d%d%d%d)-(%d%d)-(%d%d)")
  return y and tonumber(y .. m .. d) or 1
end

local function raw_url(n, path)
  local parts = {}
  for seg in path:gmatch("[^/]+") do parts[#parts + 1] = util.urlencode(seg) end
  return RAW .. "/" .. n.full_name .. "/" .. util.urlencode(n.branch) .. "/" .. table.concat(parts, "/")
end

local function repo(rid)
  local key = "repo:" .. rid
  local hit = cache.get(key, 6 * 3600)
  local n = hit and json.decode(hit)
  if n then return n end
  n = norm(get_json(API .. "/repositories/" .. rid))
  if n then cache.put(key, json.encode(n)) end
  return n
end

local function cart_kind(path)
  local lp = path:lower()
  if lp:match("%.p8%.png$") then return "p8.png" end
  if lp:match("%.p8$") then return "p8" end
end

-- Which cart in a repository to install, and its licence file. The best
-- cart: named like the repository, near the top, a .p8.png before a .p8, not
-- in a test / example / library folder.
local function cart_info(n)
  local key = "cart:" .. n.id .. ":" .. tostring(n.pushed_at)
  local hit = cache.get(key)
  local info = hit and json.decode(hit)
  if info then return info end
  local tree = get_json(API .. "/repos/" .. n.full_name .. "/git/trees/" .. util.urlencode(n.branch) .. "?recursive=1")
  info = { carts = 0 }
  local want, best = util.slug(n.name, 52), nil
  for _, e in ipairs(tree and tree.tree or {}) do
    if type(e) == "table" and e.type == "blob" and type(e.path) == "string" then
      local kind = cart_kind(e.path)
      local size = tonumber(e.size) or 0
      if kind and size > 0 and size <= 2 * 1024 * 1024 then
        info.carts = info.carts + 1
        local lp = e.path:lower()
        local depth = select(2, e.path:gsub("/", ""))
        local stem = util.slug((e.path:match("([^/]+)$"):gsub("%.[pP]8%.[pP][nN][gG]$", ""):gsub("%.[pP]8$", "")), 52)
        local score = depth * 10 + (kind == "p8.png" and 0 or 1) + #e.path / 1000
        if stem == want or want:find(stem, 1, true) == 1 then score = score - 100 end
        if lp:find("test", 1, true) or lp:find("example", 1, true) or lp:find("lib", 1, true) or lp:find("template", 1, true) then score = score + 50 end
        if not best or score < best.score then best = { path = e.path, size = size, kind = kind, score = score } end
      elseif not e.path:find("/", 1, true) and (e.path:upper():match("^LICEN[CS]E") or e.path:upper():match("^COPYING")) then
        if not info.license_path or #e.path < #info.license_path then info.license_path = e.path end
      end
    end
  end
  if best then info.path, info.size, info.kind = best.path, best.size, best.kind end
  cache.put(key, json.encode(info))
  if info.kind == "p8.png" then cache.put("art:" .. n.id, raw_url(n, info.path)) end
  if info.size then cache.put("size:" .. n.id, tostring(info.size)) end
  return info
end

-- The licence text, and the copyright line in it (not the licence's own
-- "Copyright (C) Free Software Foundation" or a template's "[name]").
local function licence_text(n, info)
  if not info.license_path then return nil end
  local key = "lic:" .. n.id .. ":" .. tostring(n.pushed_at)
  local text = cache.get(key)
  if not text then
    local ok, r = pcall(get, raw_url(n, info.license_path), 64 * 1024)
    if not ok or r.status ~= 200 then return nil end
    text = r.body
    cache.put(key, text)
  end
  return text
end

local function copyright_of(text)
  for line in tostring(text or ""):gmatch("[^\r\n]+") do
    local l = line:match("^%s*(.-)%s*$")
    if (l:match("^Copyright") or l:match("^%(c%)") or l:match("^\194\169")) and l:match("%d%d%d%d")
       and not l:find("Free Software Foundation", 1, true) and not l:find("[", 1, true) and #l <= 300 then
      return l
    end
  end
end

local function title_of(n)
  local t = n.name:gsub("[-_]+", " ")
  return t
end

local function tags_of(n)
  local t = {}
  for _, v in ipairs(type(n.topics) == "table" and n.topics or {}) do
    if type(v) == "string" and not SKIP_TAGS[v] and #t < 10 then t[#t + 1] = v end
  end
  return t
end

-- One repository -> one store item. full: with the licence details (detail()).
local function item(n, full)
  if not n or not OPEN[n.spdx] then return nil end
  local it = {
    id = to_id(n), title = title_of(n), format = "pico8", version = version_of(n),
    creator = n.login, license = n.spdx, section = "PICO-8", description = n.description,
    tags = tags_of(n),
  }
  it.size = tonumber(cache.get("size:" .. n.id) or "")     -- known once the item was opened
  local art = cache.get("art:" .. n.id)
  if art then it.art = { icon = art, card = art }
  elseif n.avatar then it.art = { icon = n.avatar .. (n.avatar:find("?", 1, true) and "&" or "?") .. "s=256" } end
  if not full then return it end

  local info = cart_info(n)
  local text = licence_text(n, info)
  if info.kind == "p8.png" then local u = raw_url(n, info.path); it.art = { icon = u, card = u } end
  it.size = info.size
  local notes = { (n.description and n.description ~= "") and n.description or nil,
                  "By " .. n.login .. ", from github.com/" .. n.full_name .. ". Licence: " .. n.spdx .. "." }
  if not info.path then
    notes[#notes + 1] = "No PICO-8 cart file (.p8 or .p8.png) was found in this repository, so it cannot be installed."
  elseif info.carts > 1 then
    notes[#notes + 1] = "The repository has " .. info.carts .. " carts; this installs " .. info.path .. "."
  end
  local d = {}
  for i = 1, 3 do if notes[i] then d[#d + 1] = notes[i] end end
  it.description = table.concat(d, "\n\n")
  it.license_note = "GitHub identifies this repository's licence as " .. n.spdx ..
    ". The bridge takes it to cover the cart; if the repository says its music, art or other parts are under other terms, those apply."
  it.copyright = copyright_of(text)
  it.license_text = text
  local links = { { type = "source", url = n.html_url, label = "Repository" } }
  if info.license_path then
    links[#links + 1] = { type = "license", url = n.html_url .. "/blob/" .. util.urlencode(n.branch) .. "/" .. util.urlencode(info.license_path), label = "Licence text" }
  end
  links[#links + 1] = { type = "author", url = "https://github.com/" .. n.login, label = n.login }
  if n.homepage then links[#links + 1] = { type = "website", url = n.homepage, label = "Game page" } end
  if n.has_issues then links[#links + 1] = { type = "issues", url = n.html_url .. "/issues" } end
  it.links = links
  return it
end

function info()
  return {
    name = "PICO-8 carts on GitHub",
    description = "Open-source PICO-8 games from GitHub, for the PICO-8 engine.",
    home = "https://github.com/topics/pico-8",
    sections = { "Games", "Everything", "Recently updated" },
    page_size = PER_PAGE,
  }
end

function list(q)
  local sec = SECTION[q.section or ""] or SECTION.Games
  local text = QUERY .. sec.extra
  if q.query and q.query ~= "" then text = text .. " " .. q.query:gsub("%c", " "):sub(1, 100) end
  local url = API .. "/search/repositories?q=" .. util.urlencode(text) .. "&sort=" .. sec.sort ..
              "&order=desc&per_page=" .. PER_PAGE .. "&page=" .. q.page
  local key = "list:" .. url
  local hit = cache.get(key, 15 * 60)
  local page = hit and json.decode(hit)
  if not page then
    if q.page > math.floor(1000 / PER_PAGE) then return { items = {}, pages = q.page - 1, total = 0 } end
    local data = get_json(url) or {}
    page = { total = tonumber(data.total_count) or 0, repos = {} }
    for _, r in ipairs(type(data.items) == "table" and data.items or {}) do
      local n = norm(r)
      if n and OPEN[n.spdx] then
        page.repos[#page.repos + 1] = n
        cache.put("repo:" .. n.id, json.encode(n))
      end
    end
    cache.put(key, json.encode(page))
  end
  local items = {}
  for _, n in ipairs(page.repos or {}) do items[#items + 1] = item(n, false) end
  local pages = math.min(math.max(1, math.ceil(page.total / PER_PAGE)), math.floor(1000 / PER_PAGE))
  return { items = items, pages = pages, total = page.total }
end

function detail(id)
  local rid = id:match("%-(%d+)$")
  if not rid then return nil end
  local n = repo(rid)
  if not n or to_id(n) ~= id then return nil end
  return item(n, true)
end

function fetch(id, pkg)
  local rid = id:match("%-(%d+)$")
  local n = rid and repo(rid)
  if not n or not OPEN[n.spdx] then error("this repository is not available") end
  local info = cart_info(n)
  if not info.path then error("this repository has no PICO-8 cart file (.p8 or .p8.png)") end
  local name = util.slug(n.name, 40)
  if name == "" then name = "cart" end
  local ok, err = pkg:add_url("content/" .. name .. "." .. info.kind, raw_url(n, info.path))
  if not ok then error("the cart could not be fetched: " .. tostring(err)) end
end
