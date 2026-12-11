-- SPDX-License-Identifier: MIT
-- Copyright (c) 2026 The Pinstant SDK authors
-- Test-only bridge (tests/host/run_bridge_tests.py): list(q) runs the
-- command in q.query and logs the outcome; fetch(id) tries what its id says.

local function show(tag, a, b)
  if a == nil or a == false then log(tag .. " REFUSED " .. tostring(b)) else log(tag .. " OK " .. tostring(a)) end
end

local function many(unit, bytes)           -- about `bytes` of repeated `unit` (string.rep is capped)
  local chunk, t = string.rep(unit, 4096 // #unit + 1), {}
  for i = 1, bytes // #chunk do t[i] = chunk end
  return table.concat(t)
end

local CMD = {}
function CMD.get(url)
  local r, err = http.get(url)
  show("get", r and (r.status .. " " .. #r.body), err)
end
function CMD.head(url) show("head", (function(r, e) if r then return r.status .. " " .. r.size end return nil, e end)(http.head(url))) end
function CMD.read(arg)
  local folder, path = arg:match("^([^|]*)|(.*)$")
  local d, err = files.read(folder, path)
  show("read", d and #d, err)
end
function CMD.ls(arg)
  local folder, sub = arg:match("^([^|]*)|(.*)$")
  local d, err = files.list(folder, sub ~= "" and sub or nil)
  show("ls", d and #d, err)
end
function CMD.cacheput(n)
  local ok, err = cache.put("k", many("x", tonumber(n) + 4096):sub(1, tonumber(n)))
  show("cacheput", ok, err)
  show("cacheget", cache.get("k") and #cache.get("k"), "missing")
end
function CMD.loop() while true do end end
function CMD.mem() local t = {} for i = 1, 1e9 do t[i] = string.rep("x", 1000) .. i end end
function CMD.err() error("deliberate failure") end
function CMD.json(text)
  local v, err = json.decode(text)
  show("json", v ~= nil and json.encode(v), err)
end
-- long host calls: they must be spread over polls (the test reads the longest poll)
function CMD.bigjson(n)
  local unit = '[1,22,333,{"k":"vvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvv"}],'
  local text = "[" .. many(unit, tonumber(n)) .. "0]"
  local v, err = json.decode(text)
  show("bigjson", v and (#text .. " bytes " .. #v .. " values"), err)
end
function CMD.bigstr(n)
  local v, err = json.decode('["' .. many("s", tonumber(n)) .. '"]')
  show("bigstr", v and (#v[1] > 1800000 and "long" or "short"), err)
end
function CMD.biglist()
  local d, err = files.list("games", "many")
  show("biglist", d and #d, err)
end
function CMD.bigread()
  local d, err = files.read("games", "one-mib.bin")
  show("bigread", d and #d, err)
end
function CMD.globals()
  local n = 0
  for _, k in ipairs({ "io", "os", "debug", "package", "require", "dofile", "loadfile", "coroutine" }) do
    if _G[k] ~= nil then n = n + 1 end
  end
  log("globals " .. n .. " " .. tostring(string.dump))
end

local GOOD = { id = "good", title = "Good", format = "nes", version = 3,
               art = { icon = "http://127.0.0.1/a.png", card = "https://elsewhere.example.org/b.png" },
               -- fields a script might add to try to change the package: all ignored
               entry = "game.elf", permissions = { "storage.all" }, type = "shell", sdk_api = 1 }

function info() return { name = "Probe", sections = { "All" } } end

function list(q)
  if q.query then
    local cmd, arg = q.query:match("^(%a+) ?(.*)$")
    if cmd == "items" then
      return { items = { GOOD,
                         { id = "Bad Id", title = "x", format = "nes" },
                         { id = "wrong-format", title = "x", format = "gba" },
                         { id = "no-title", format = "nes" },
                         "not a table",
                         setmetatable({}, { __index = function() error("metatable ran") end }),
                       }, pages = 1 }
    end
    if CMD[cmd] then CMD[cmd](arg) end
  end
  return { items = { GOOD }, pages = 1, total = 1 }
end

-- Licence details, with things the host must leave out: a plain-http link,
-- an address too long for a QR code, a repeat, an unnamed part.
local function licence(it)
  it.home = "https://example.org/lic"
  it.license = "CC-BY-NC-SA-4.0"
  it.license_note = "The music is not covered.\nAsk the author."
  it.copyright = "(c) 2026 Probe Author\nsecond line"
  it.license_text = "Licence text\nline two"
  it.links = {
    { type = "homepage", url = "https://example.org/home" },
    { type = "source", url = "https://example.org/src", label = "Source code" },
    { type = "made-up", url = "https://example.org/other" },
    { type = "author", url = "http://example.org/plain" },
    { type = "docs", url = "https://example.org/" .. string.rep("a", 300) },
    { type = "website", url = "https://example.org/lic" },
    "not a table",
  }
  it.third_party = {
    { name = "Lib", license = "MIT", version = "1.2", copyright = "(c) Lib people", url = "https://lib.example.org", note = "n" },
    { license = "MIT" },
    { name = "Bare" },
  }
end

function detail(id)
  local it = {}
  for k, v in pairs(GOOD) do it[k] = v end
  it.id = id
  if id == "lic" then licence(it) end
  return it
end

function fetch(id, pkg)
  if id == "elf" then show("add", pkg:add_data("game.elf", "x")) end
  if id == "manifest" then show("add", pkg:add_data("manifest.json", "{}")) end
  if id == "trav" then show("add", pkg:add_file("content/x.nes", "games", "../secret.txt")) end
  if id == "unapproved" then show("add", pkg:add_file("content/x.nes", "unapproved", "a.nes")) end
  if id == "undeclared" then show("add", pkg:add_file("content/x.nes", "other", "a.nes")) end
  if id == "big" then show("add", pkg:add_file("content/big.nes", "games", "big.bin")) end
  if id == "none" then return end
  if id == "url" then show("add", pkg:add_url("content/dl.nes", "http://127.0.0.1:" .. cache.get("port") .. "/rom")) return end
  if id == "urlbig" then show("add", pkg:add_url("content/dl.nes", "http://127.0.0.1:" .. cache.get("port") .. "/big")) end
  assert(pkg:add_data("content/" .. id .. ".nes", "NES\26data for " .. id))
end
