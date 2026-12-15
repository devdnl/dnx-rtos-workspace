#!/usr/bin/env lua

--[[============================================================================
@file   appsetedit.lua

@author Daniel Zorychta

@brief  Editor of programs and libraries of an appset (TUI by dialog program
        or command line). Packages of the workspace are placed in
        packages/<source>/apps/<name> (programs) and
        packages/<source>/libs/<name> (libraries), the source "dnx" contains
        packages of dnx RTOS, other sources are own packages of projects. The
        appset contains packages as <name>.mk files and local programs and
        libraries (directories with Makefile.in). The editor adds and removes
        the <name>.mk files, local ones are not changed. Description,
        category and dependencies (libraries) of a package are read from
        pkg.lua of its directory:

            return {
                description = "HTTP server with Lua script support",
                category    = { "network", "security" }, -- one or more
                depends     = { "lua", "bs" },           -- libraries (optional)
                essential   = true,                      -- library needed by all (optional)
            }

        MIT License

        Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>

        Permission is hereby granted, free of charge, to any person obtaining
        a copy of this software and associated documentation files (the
        "Software"), to deal in the Software without restriction, including
        without limitation the rights to use, copy, modify, merge, publish,
        distribute, sublicense, and/or sell copies of the Software, and to
        permit persons to whom the Software is furnished to do so, subject to
        the following conditions:

        The above copyright notice and this permission notice shall be included
        in all copies or substantial portions of the Software.

        THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
        OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
        FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
        THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
        OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
        ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
        OTHER DEALINGS IN THE SOFTWARE.

==============================================================================]]

--==============================================================================
-- LOCAL OBJECTS
--==============================================================================
local USAGE = [[
Usage: appsetedit.lua [options] <appset directory>

Without options of changes the editor runs in the terminal (dialog program).
Packages are named by name or <source>/<name> (the same name in more sources).

Options:
  -l, --list              list programs and libraries of the appset
  -a, --available         list packages of the workspace (* in the appset)
  -C, --category CAT      only packages of the category (--list, --available)
  -c, --check             check the appset (dependencies, missing packages),
                          exit code 1 on error
  --add-prog NAME[,...]   add programs
  --remove-prog NAME[,...]
                          remove programs (.mk files)
  --add-lib NAME[,...]    add libraries
  --remove-lib NAME[,...] remove libraries (.mk files)
  -d, --deps              add missing libraries needed by the appset
  -f, --force             remove libraries needed by other packages
  -m, --migrate           convert .mk files of the old format (common/apps,
                          common/libs) to packages/dnx
  -n, --dry-run           show changes, do not write files
  -w, --workspace DIR     workspace directory (default: ../.. of this script)
  -h, --help              this help
]]

-- kinds of packages: key, directory in appset and in source, variable of
-- root path, variable of the old format, title
local KINDS = {
    {
        key = "programs",
        dir = "programs",
        pkgdir = "apps",
        root = "PROG_ROOT_",
        legacy = "COMMON_APPS",
        title = "Programs",
    },
    {
        key = "libs",
        dir = "libs",
        pkgdir = "libs",
        root = "LIB_ROOT_",
        legacy = "COMMON_LIBS",
        title = "Libraries",
    },
}

local BACKTITLE = "dnx RTOS appset editor"
local ALL = "All"
local NO_CATEGORY = "other"
local BOX_HEIGHT = 20 -- height of menus and checklists (lines, at most terminal)

--==============================================================================
-- LOCAL FUNCTIONS
--==============================================================================
--------------------------------------------------------------------------------
-- @brief  Quote string for shell (single quotes).
-- @param  s        string
-- @return quoted string
--------------------------------------------------------------------------------
local function sq(s)
    return "'" .. tostring(s):gsub("'", "'\\''") .. "'"
end

--------------------------------------------------------------------------------
-- @brief  Directory of path.
-- @param  path     path
-- @return directory ("." if path has no directory)
--------------------------------------------------------------------------------
local function dirname(path)
    return path:match("^(.*)/[^/]*$") or "."
end

--------------------------------------------------------------------------------
-- @brief  List directory: names of files and directories (without hidden).
-- @param  path     directory
-- @return table name -> "dir" or "file", nil if directory does not exist
--------------------------------------------------------------------------------
local function listdir(path)
    local h = io.popen("ls -1Lp " .. sq(path) .. " 2>/dev/null")
    if h == nil then
        return nil
    end

    local list = {}
    local any = false
    for line in h:lines() do
        any = true
        local dir = line:match("^(.+)/$")
        if dir then
            list[dir] = "dir"
        else
            list[line] = "file"
        end
    end

    local ok = h:close()
    if not ok and not any then
        return nil
    end

    return list
end

--------------------------------------------------------------------------------
-- @brief  Check that file exists.
-- @param  path     file path
-- @return true if file exists
--------------------------------------------------------------------------------
local function file_exists(path)
    local f = io.open(path, "r")
    if f then
        f:close()
        return true
    end
    return false
end

--------------------------------------------------------------------------------
-- @brief  Read whole file.
-- @param  path     file path
-- @return content or nil
--------------------------------------------------------------------------------
local function read_file(path)
    local f = io.open(path, "r")
    if f == nil then
        return nil
    end
    local s = f:read("a")
    f:close()
    return s
end

--------------------------------------------------------------------------------
-- @brief  Sorted keys of table.
-- @param  t        table
-- @return array of keys
--------------------------------------------------------------------------------
local function sorted_keys(t)
    local keys = {}
    for k in pairs(t) do
        keys[#keys + 1] = k
    end
    table.sort(keys)
    return keys
end

--------------------------------------------------------------------------------
-- @brief  Copy of set.
-- @param  t        set
-- @return new set
--------------------------------------------------------------------------------
local function set_copy(t)
    local c = {}
    for k, v in pairs(t) do
        c[k] = v
    end
    return c
end

--------------------------------------------------------------------------------
-- @brief  Number of entries of table.
-- @param  t        table
-- @return number of entries
--------------------------------------------------------------------------------
local function count(t)
    local n = 0
    for _ in pairs(t) do
        n = n + 1
    end
    return n
end

--------------------------------------------------------------------------------
-- @brief  Split comma separated list.
-- @param  s        string
-- @return array of names
--------------------------------------------------------------------------------
local function split_list(s)
    local list = {}
    for name in s:gmatch("[^,%s]+") do
        list[#list + 1] = name
    end
    return list
end

--------------------------------------------------------------------------------
-- @brief  Content of .mk file of package (the same as the build expects, see
--         tools/appset/README.md).
-- @param  kind     kind of package (KINDS entry)
-- @param  pkg      package
-- @return file content
--------------------------------------------------------------------------------
local function mk_content(kind, pkg)
    local var = pkg.name:gsub("[-.]", "_"):upper()
    local dir = "$(PACKAGES)/" .. pkg.source .. "/" .. kind.pkgdir
    return "# Makefile for GNU make\n\n"
        .. kind.root
        .. var
        .. " = "
        .. dir
        .. "/\n"
        .. "include "
        .. dir
        .. "/"
        .. pkg.name
        .. "/Makefile.in\n"
end

--------------------------------------------------------------------------------
-- @brief  Load description of package (pkg.lua). The file is loaded in empty
--         environment (data only).
-- @param  path     path of pkg.lua
-- @return package table (description, categories, depends, essential), error
--------------------------------------------------------------------------------
local function load_pkg(path)
    local pkg = { description = "", categories = { NO_CATEGORY }, depends = {}, essential = false }

    if not file_exists(path) then
        return pkg, nil
    end

    local chunk, err = loadfile(path, "t", {})
    if chunk == nil then
        return pkg, err
    end

    local ok, t = pcall(chunk)
    if not ok or type(t) ~= "table" then
        return pkg, path .. ": does not return a table"
    end

    if type(t.description) == "string" then
        pkg.description = t.description
    end

    -- category: array of names (a single name as a string is accepted too)
    local cats = {}
    if type(t.category) == "string" and t.category ~= "" then
        cats[1] = t.category
    elseif type(t.category) == "table" then
        for _, c in ipairs(t.category) do
            if type(c) == "string" and c ~= "" then
                cats[#cats + 1] = c
            end
        end
    end
    if #cats > 0 then
        pkg.categories = cats
    end

    pkg.essential = t.essential == true

    if type(t.depends) == "table" then
        for _, d in ipairs(t.depends) do
            if type(d) == "string" then
                pkg.depends[#pkg.depends + 1] = d
            end
        end
    end

    return pkg, nil
end

--------------------------------------------------------------------------------
-- @brief  Check that package is in category.
-- @param  pkg      package
-- @param  category category or nil (any)
-- @return true if package is in category
--------------------------------------------------------------------------------
local function in_category(pkg, category)
    if category == nil then
        return true
    end
    for _, c in ipairs(pkg.categories) do
        if c == category then
            return true
        end
    end
    return false
end

--------------------------------------------------------------------------------
-- @brief  Scan packages of the workspace.
-- @param  state    state
-- @return true on success, error message
--------------------------------------------------------------------------------
local function scan_packages(state)
    local root = state.ws .. "/packages"
    local sources = listdir(root)
    if sources == nil then
        return false, "directory not found: " .. root
    end

    for _, kind in ipairs(KINDS) do
        local k = { kind = kind, avail = {}, byname = {} }

        -- all packages of all sources
        local list = {}
        for _, source in ipairs(sorted_keys(sources)) do
            if sources[source] == "dir" then
                local dir = root .. "/" .. source .. "/" .. kind.pkgdir
                for name, type_ in pairs(listdir(dir) or {}) do
                    if type_ == "dir" and file_exists(dir .. "/" .. name .. "/Makefile.in") then
                        local pkg, err = load_pkg(dir .. "/" .. name .. "/pkg.lua")
                        if err then
                            state.warnings[#state.warnings + 1] = err
                        end
                        pkg.name = name
                        pkg.source = source
                        list[#list + 1] = pkg
                        k.byname[name] = k.byname[name] or {}
                        table.insert(k.byname[name], pkg)
                    end
                end
            end
        end

        -- identifier: name, or source/name when the name is in more sources
        for _, pkg in ipairs(list) do
            if #k.byname[pkg.name] > 1 then
                pkg.id = pkg.source .. "/" .. pkg.name
            else
                pkg.id = pkg.name
            end
            k.avail[pkg.id] = pkg
        end

        state[kind.key] = k
    end

    return true, nil
end

--------------------------------------------------------------------------------
-- @brief  Find package by name or source/name.
-- @param  k        packages of kind
-- @param  ref      name or source/name
-- @return package, or nil and error message
--------------------------------------------------------------------------------
local function find_pkg(k, ref)
    local source, name = ref:match("^([^/]+)/([^/]+)$")
    if source then
        for _, pkg in ipairs(k.byname[name] or {}) do
            if pkg.source == source then
                return pkg
            end
        end
        return nil, "package not found: " .. ref
    end

    local list = k.byname[ref]
    if list == nil then
        return nil, "package not found: " .. ref
    elseif #list > 1 then
        local ids = {}
        for _, pkg in ipairs(list) do
            ids[#ids + 1] = pkg.id
        end
        return nil, "package in more sources, use " .. table.concat(ids, " or ")
    end

    return list[1]
end

--------------------------------------------------------------------------------
-- @brief  Scan appset.
-- @param  state    state
-- @return true on success, error message
--------------------------------------------------------------------------------
local function scan_appset(state)
    local appset = state.appset

    if listdir(appset) == nil then
        return false, "appset directory not found: " .. appset
    end

    for _, kind in ipairs(KINDS) do
        local k = state[kind.key]
        k.selected = {} -- id -> true (.mk files of the appset)
        k.orphans = {} -- id -> text (.mk of unknown package)
        k.custom = {} -- id -> true (.mk differs from generated one)
        k.legacy = {} -- id -> true (.mk of the old format)
        k.locals = {} -- name -> true (local packages of the appset)

        local entries = listdir(appset .. "/" .. kind.dir) or {}
        for entry, type_ in pairs(entries) do
            if entry:sub(1, 1) ~= "#" then
                local name = entry:match("^(.+)%.mk$")
                if type_ == "file" and name then
                    local content = read_file(appset .. "/" .. kind.dir .. "/" .. entry) or ""
                    local source, pkgdir, inc =
                        content:match("include%s+%$%(PACKAGES%)/([^/%s]+)/([^/%s]+)/([^/%s]+)/Makefile%.in")
                    local legacy = content:match("include%s+%$%(" .. kind.legacy .. "%)/([^/%s]+)/Makefile%.in")
                    local pkg

                    if source then
                        pkg = find_pkg(k, source .. "/" .. inc)
                        if pkgdir ~= kind.pkgdir then
                            pkg = nil
                        end
                        if pkg == nil then
                            k.orphans[name] = "packages/" .. source .. "/" .. pkgdir .. "/" .. inc .. " not found"
                        end
                    elseif legacy then
                        pkg = find_pkg(k, "dnx/" .. legacy)
                        if pkg then
                            k.legacy[pkg.id] = true
                        else
                            k.orphans[name] = "old format, " .. legacy .. " not found in packages/dnx"
                        end
                    else
                        pkg = find_pkg(k, name)
                        if pkg == nil then
                            k.orphans[name] = "unknown content of " .. entry
                        end
                    end

                    if pkg then
                        if pkg.name ~= name then
                            k.orphans[name] = entry .. " includes package " .. pkg.id
                        else
                            k.selected[pkg.id] = true
                            if
                                not k.legacy[pkg.id]
                                and content:gsub("%s+$", "") ~= mk_content(kind, pkg):gsub("%s+$", "")
                            then
                                k.custom[pkg.id] = true
                            end
                        end
                    end
                elseif type_ == "dir" and file_exists(appset .. "/" .. kind.dir .. "/" .. entry .. "/Makefile.in") then
                    k.locals[entry] = true
                end
            end
        end

        k.initial = set_copy(k.selected)
        k.rewrite = {} -- id -> true (.mk files to write again: old format)
        k.drop = {} -- name -> true (.mk files of orphans to remove)
    end

    return true, nil
end

--------------------------------------------------------------------------------
-- @brief  Check that library dependency is satisfied.
-- @param  state    state
-- @param  dep      name or source/name of library
-- @return true if the library is in the appset
--------------------------------------------------------------------------------
local function dep_satisfied(state, dep)
    local L = state.libs
    local source, name = dep:match("^([^/]+)/([^/]+)$")
    if source == nil then
        name = dep
        if L.locals[name] then
            return true
        end
    end

    for id in pairs(L.selected) do
        local pkg = L.avail[id]
        if pkg and pkg.name == name and (source == nil or pkg.source == source) then
            return true
        end
    end

    return false
end

--------------------------------------------------------------------------------
-- @brief  Libraries needed by the selected packages (dependencies of selected
--         programs and libraries and essential libraries).
-- @param  state    state
-- @return table dependency -> {users = array, source = source of first user}
--------------------------------------------------------------------------------
local function needed_libs(state)
    local needed = {}
    local P, L = state.programs, state.libs

    local function add(dep, user, source)
        needed[dep] = needed[dep] or { users = {}, source = source }
        table.insert(needed[dep].users, user)
    end

    for _, k in ipairs({ P, L }) do
        for id in pairs(k.selected) do
            local pkg = k.avail[id]
            if pkg then
                for _, d in ipairs(pkg.depends) do
                    add(d, id, pkg.source)
                end
            end
        end
    end

    -- essential libraries are needed by every appset that has some programs
    if next(P.selected) or next(P.locals) then
        for _, pkg in pairs(L.avail) do
            if pkg.essential then
                add(pkg.id, "essential", pkg.source)
            end
        end
    end

    for _, n in pairs(needed) do
        table.sort(n.users)
    end

    return needed
end

--------------------------------------------------------------------------------
-- @brief  Missing libraries: needed, not in the appset (and not local).
-- @param  state    state
-- @return table dependency -> needed entry
--------------------------------------------------------------------------------
local function missing_libs(state)
    local missing = {}
    for dep, n in pairs(needed_libs(state)) do
        if not dep_satisfied(state, dep) then
            missing[dep] = n
        end
    end
    return missing
end

--------------------------------------------------------------------------------
-- @brief  Library of dependency: the only one of the name, or the one of the
--         source of the package that needs it.
-- @param  state    state
-- @param  dep      dependency
-- @param  source   source of the package that needs the library
-- @return package or nil
--------------------------------------------------------------------------------
local function resolve_dep(state, dep, source)
    local L = state.libs
    local pkg = find_pkg(L, dep)
    if pkg then
        return pkg
    end

    for _, p in ipairs(L.byname[dep] or {}) do
        if p.source == source then
            return p
        end
    end

    return nil
end

--------------------------------------------------------------------------------
-- @brief  Add missing libraries (repeated, a new library can need other
--         libraries).
-- @param  state    state
-- @param  ignore   set of dependencies not added (removed by the user), optional
-- @return array of added libraries, array of not resolved dependencies
--------------------------------------------------------------------------------
local function add_missing_libs(state, ignore)
    local L = state.libs
    local added, unknown = {}, {}
    local seen = {}
    ignore = ignore or {}

    while true do
        local changed = false
        for dep, n in pairs(missing_libs(state)) do
            local pkg = resolve_dep(state, dep, n.source)
            if ignore[dep] or (pkg and ignore[pkg.id]) then
                seen[dep] = true
            elseif pkg then
                L.selected[pkg.id] = true
                added[#added + 1] = pkg.id
                changed = true
            elseif not seen[dep] then
                seen[dep] = true
                unknown[#unknown + 1] = dep
            end
        end
        if not changed then
            break
        end
    end

    table.sort(added)
    table.sort(unknown)
    return added, unknown
end

--------------------------------------------------------------------------------
-- @brief  Text of library list with users ("lua (httpsrv, luadnx)").
-- @param  libs     table dependency -> needed entry
-- @return array of lines
--------------------------------------------------------------------------------
local function libs_lines(libs)
    local lines = {}
    for _, dep in ipairs(sorted_keys(libs)) do
        lines[#lines + 1] = dep .. " (" .. table.concat(libs[dep].users, ", ") .. ")"
    end
    return lines
end

--------------------------------------------------------------------------------
-- @brief  Selected packages of the same name (the same .mk file).
-- @param  k        packages of kind
-- @return array of names
--------------------------------------------------------------------------------
local function name_conflicts(k)
    local names, conflicts = {}, {}
    for id in pairs(k.selected) do
        local pkg = k.avail[id]
        local name = pkg and pkg.name or id
        if names[name] or k.locals[name] then
            conflicts[name] = true
        end
        names[name] = true
    end
    return sorted_keys(conflicts)
end

--------------------------------------------------------------------------------
-- @brief  Changes of the appset: added, removed and rewritten .mk files.
-- @param  state    state
-- @return array of {kind, id, op} (op: "+", "-", "~")
--------------------------------------------------------------------------------
local function changes(state)
    local list = {}
    for _, kind in ipairs(KINDS) do
        local k = state[kind.key]
        for _, id in ipairs(sorted_keys(k.initial)) do
            if not k.selected[id] then
                list[#list + 1] = { kind = kind, id = id, op = "-" }
            end
        end
        for _, name in ipairs(sorted_keys(k.drop)) do
            list[#list + 1] = { kind = kind, id = name, op = "-" }
        end
        for _, id in ipairs(sorted_keys(k.selected)) do
            if not k.initial[id] then
                list[#list + 1] = { kind = kind, id = id, op = "+" }
            elseif k.rewrite[id] then
                list[#list + 1] = { kind = kind, id = id, op = "~" }
            end
        end
    end
    return list
end

--------------------------------------------------------------------------------
-- @brief  Name of .mk file of package.
-- @param  k        packages of kind
-- @param  id       identifier of package (or name of orphan)
-- @return name of file in appset
--------------------------------------------------------------------------------
local function mk_name(k, id)
    local pkg = k.avail[id]
    return (pkg and pkg.name or id) .. ".mk"
end

--------------------------------------------------------------------------------
-- @brief  Text of changes.
-- @param  state    state
-- @param  list     changes
-- @return array of lines
--------------------------------------------------------------------------------
local function changes_lines(state, list)
    local lines = {}
    for _, c in ipairs(list) do
        local k = state[c.kind.key]
        local note = ""
        if c.op == "-" and k.custom[c.id] then
            note = " (modified .mk file)"
        elseif c.op == "~" then
            note = " (new format)"
        elseif k.avail[c.id] and k.avail[c.id].source ~= "dnx" then
            note = " (" .. k.avail[c.id].source .. ")"
        end
        lines[#lines + 1] = c.op .. " " .. c.kind.dir .. "/" .. mk_name(k, c.id) .. note
    end
    return lines
end

--------------------------------------------------------------------------------
-- @brief  Write changes to the appset.
-- @param  state    state
-- @return true on success, error message
--------------------------------------------------------------------------------
local function save(state)
    -- removed files first: a package can be replaced by package of the same
    -- name of other source
    local list = changes(state)
    table.sort(list, function(a, b)
        return (a.op == "-" and 0 or 1) < (b.op == "-" and 0 or 1)
    end)

    for _, c in ipairs(list) do
        local k = state[c.kind.key]
        local dir = state.appset .. "/" .. c.kind.dir
        local path = dir .. "/" .. mk_name(k, c.id)

        if c.op == "-" then
            local ok, err = os.remove(path)
            if not ok then
                return false, err
            end
        else
            os.execute("mkdir -p " .. sq(dir))
            local f, err = io.open(path, "w")
            if f == nil then
                return false, err
            end
            f:write(mk_content(c.kind, k.avail[c.id]))
            f:close()
        end
    end

    for _, kind in ipairs(KINDS) do
        local k = state[kind.key]
        for id in pairs(k.rewrite) do
            k.legacy[id] = nil
        end
        for name in pairs(k.drop) do
            k.orphans[name] = nil
        end
        k.rewrite = {}
        k.drop = {}
        k.initial = set_copy(k.selected)
        for _, t in ipairs({ k.custom, k.legacy }) do
            for id in pairs(t) do
                if not k.selected[id] then
                    t[id] = nil
                end
            end
        end
    end

    return true, nil
end

--------------------------------------------------------------------------------
-- @brief  Mark .mk files of the old format to be written again.
-- @param  state    state
-- @return number of files
--------------------------------------------------------------------------------
local function migrate(state)
    local n = 0
    for _, kind in ipairs(KINDS) do
        local k = state[kind.key]
        for id in pairs(k.legacy) do
            if k.selected[id] and k.initial[id] then
                k.rewrite[id] = true
                n = n + 1
            end
        end
    end
    return n
end

--------------------------------------------------------------------------------
-- @brief  Number of .mk files of the old format not converted yet.
-- @param  state    state
-- @return number of files
--------------------------------------------------------------------------------
local function legacy_count(state)
    local n = 0
    for _, kind in ipairs(KINDS) do
        local k = state[kind.key]
        for id in pairs(k.legacy) do
            if not k.rewrite[id] then
                n = n + 1
            end
        end
    end
    return n
end

--------------------------------------------------------------------------------
-- @brief  Report of check of the appset.
-- @param  state    state
-- @return array of errors, array of notes
--------------------------------------------------------------------------------
local function check(state)
    local errors, notes = {}, {}

    for _, kind in ipairs(KINDS) do
        local k = state[kind.key]
        for _, name in ipairs(sorted_keys(k.orphans)) do
            if not k.drop[name] then
                errors[#errors + 1] = kind.dir .. "/" .. name .. ".mk: " .. k.orphans[name]
            end
        end
        for _, id in ipairs(sorted_keys(k.legacy)) do
            if not k.rewrite[id] then
                errors[#errors + 1] = kind.dir .. "/" .. mk_name(k, id) .. ": old format (common/), use --migrate"
            end
        end
        for _, name in ipairs(name_conflicts(k)) do
            errors[#errors + 1] = kind.dir .. "/" .. name .. ": selected more packages of the same name"
        end
        for _, name in ipairs(sorted_keys(k.locals)) do
            notes[#notes + 1] = "local " .. kind.dir .. "/" .. name .. " (not changed by the editor)"
        end
        for _, id in ipairs(sorted_keys(k.custom)) do
            if k.selected[id] then
                notes[#notes + 1] = kind.dir .. "/" .. mk_name(k, id) .. " differs from the generated file"
            end
        end
    end

    for _, line in ipairs(libs_lines(missing_libs(state))) do
        errors[#errors + 1] = "missing library: " .. line
    end

    for _, w in ipairs(state.warnings) do
        notes[#notes + 1] = w
    end

    return errors, notes
end

--------------------------------------------------------------------------------
-- @brief  Print list of the appset.
-- @param  state    state
-- @param  category category filter or nil
-- @return None
--------------------------------------------------------------------------------
local function print_list(state, category)
    for _, kind in ipairs(KINDS) do
        local k = state[kind.key]
        print(kind.title .. ":")

        local rows = {}
        for id in pairs(k.selected) do
            local pkg = k.avail[id]
            if in_category(pkg, category) then
                rows[#rows + 1] = { pkg.name, pkg.source, table.concat(pkg.categories, ","), pkg.description }
            end
        end
        if category == nil then
            for name in pairs(k.locals) do
                rows[#rows + 1] = { name, "local", "", "" }
            end
            for name, text in pairs(k.orphans) do
                rows[#rows + 1] = { name, "missing", "", text }
            end
        end

        table.sort(rows, function(a, b)
            return a[1] < b[1]
        end)

        for _, r in ipairs(rows) do
            print(string.format("  %-22s %-10s %-18s %s", r[1], r[2], r[3], r[4]))
        end
    end
end

--------------------------------------------------------------------------------
-- @brief  Print packages of the workspace.
-- @param  state    state
-- @param  category category filter or nil
-- @return None
--------------------------------------------------------------------------------
local function print_available(state, category)
    for _, kind in ipairs(KINDS) do
        local k = state[kind.key]
        print(kind.title .. ":")
        for _, id in ipairs(sorted_keys(k.avail)) do
            local pkg = k.avail[id]
            if in_category(pkg, category) then
                print(
                    string.format(
                        "%s %-22s %-10s %-18s %s",
                        (k.selected and k.selected[id]) and "*" or " ",
                        pkg.name,
                        pkg.source,
                        table.concat(pkg.categories, ","),
                        pkg.description
                    )
                )
            end
        end
    end
end

--------------------------------------------------------------------------------
-- @brief  Run dialog program.
-- @param  args     arguments of dialog (shell quoted)
-- @return exit code (0: OK/Yes, 1: Cancel/No, 3: Extra, 255: ESC), output
--------------------------------------------------------------------------------
local function dialog(args)
    local h = io.popen("dialog --backtitle " .. sq(BACKTITLE) .. " --stdout " .. args)
    if h == nil then
        return 255, ""
    end
    local out = h:read("a") or ""
    local ok, reason, code = h:close()
    if ok then
        code = 0
    elseif reason ~= "exit" or type(code) ~= "number" then
        code = 255
    end
    return code, out
end

--------------------------------------------------------------------------------
-- @brief  Size of menu or checklist: BOX_HEIGHT lines (at most the terminal
--         without the back title and margins), list fills the box, width is
--         automatic (by content).
-- @param  text     text of the box
-- @return " height width list-height " (arguments of dialog)
--------------------------------------------------------------------------------
local function box_size(text)
    local rows, cols = 24, 80
    local h = io.popen("stty size </dev/tty 2>/dev/null")
    if h then
        local r, c = (h:read("a") or ""):match("(%d+)%s+(%d+)")
        h:close()
        rows, cols = tonumber(r) or rows, tonumber(c) or cols
    end

    local height = math.max(math.min(BOX_HEIGHT, rows - 4), 10)
    local width = math.max(cols - 4, 40) -- the widest box (wrapping of text)

    -- lines of text (wrapped to the width of the box)
    local lines = 0
    for line in (text .. "\n"):gmatch("([^\n]*)\n") do
        lines = lines + math.max(1, math.ceil(#line / (width - 4)))
    end

    -- borders, text, empty line, list frame and buttons
    local list = math.max(height - lines - 6, 1)

    return " " .. height .. " 0 " .. list .. " "
end

--------------------------------------------------------------------------------
-- @brief  Message box.
-- @param  title    title
-- @param  text     text
-- @return None
--------------------------------------------------------------------------------
local function msgbox(title, text)
    dialog("--title " .. sq(title) .. " --msgbox " .. sq(text) .. " 0 0")
end

--------------------------------------------------------------------------------
-- @brief  Yes/no box.
-- @param  title    title
-- @param  text     text
-- @param  yes      label of yes button (optional)
-- @param  no       label of no button (optional)
-- @return exit code of dialog (0: yes, 1: no, 255: ESC)
--------------------------------------------------------------------------------
local function yesno(title, text, yes, no)
    local labels = ""
    if yes then
        labels = labels .. " --yes-label " .. sq(yes)
    end
    if no then
        labels = labels .. " --no-label " .. sq(no)
    end
    return (dialog("--title " .. sq(title) .. labels .. " --yesno " .. sq(text) .. " 0 0"))
end

--------------------------------------------------------------------------------
-- @brief  Ask for adding of missing libraries.
-- @param  state    state
-- @param  ignore   set of dependencies not offered (removed by the user), optional
-- @return None
--------------------------------------------------------------------------------
local function ask_missing(state, ignore)
    local missing = missing_libs(state)
    for dep in pairs(ignore or {}) do
        missing[dep] = nil
    end
    if next(missing) == nil then
        return
    end

    local text = "Libraries needed by the appset are not selected:\n\n"
        .. table.concat(libs_lines(missing), "\n")
        .. "\n\nAdd them?"

    if yesno("Dependencies", text) == 0 then
        local _, unknown = add_missing_libs(state, ignore)
        if #unknown > 0 then
            msgbox("Dependencies", "Libraries not found (or in more sources):\n\n" .. table.concat(unknown, "\n"))
        end
    end
end

--------------------------------------------------------------------------------
-- @brief  Categories of packages of kind.
-- @param  k        packages of kind
-- @return array of categories
--------------------------------------------------------------------------------
local function categories(k)
    local set = {}
    for _, pkg in pairs(k.avail) do
        for _, c in ipairs(pkg.categories) do
            set[c] = true
        end
    end
    return sorted_keys(set)
end

--------------------------------------------------------------------------------
-- @brief  Checklist of packages of category.
-- @param  state    state
-- @param  kind     kind of packages
-- @param  category category (ALL: all packages)
-- @return set of dependencies removed by the user
--------------------------------------------------------------------------------
local function edit_category(state, kind, category)
    local k = state[kind.key]
    local removed = {}

    -- packages of the category (orphans only in ALL, they can be removed)
    local ids = {}
    for id, pkg in pairs(k.avail) do
        if category == ALL or in_category(pkg, category) then
            ids[#ids + 1] = id
        end
    end
    table.sort(ids)

    local items = {}
    for _, id in ipairs(ids) do
        local pkg = k.avail[id]
        local text = pkg.description
        if category == ALL then
            text = "[" .. table.concat(pkg.categories, ", ") .. "] " .. text
        end
        if #pkg.depends > 0 then
            text = text .. " {" .. table.concat(pkg.depends, ", ") .. "}"
        end
        items[#items + 1] = sq(id) .. " " .. sq(text) .. " " .. (k.selected[id] and "on" or "off")
    end

    -- .mk files of unknown packages: unselect to remove the file
    local orphans = {}
    if category == ALL then
        for _, name in ipairs(sorted_keys(k.orphans)) do
            if k.avail[name] == nil then
                orphans[#orphans + 1] = name
                items[#items + 1] = sq(name)
                    .. " "
                    .. sq("[missing] " .. k.orphans[name])
                    .. " "
                    .. (k.drop[name] and "off" or "on")
            end
        end
    end

    local text = "Space: select, Enter: OK."
    local locals = sorted_keys(k.locals)
    if #locals > 0 then
        text = text .. "\nLocal (not changed): " .. table.concat(locals, ", ")
    end

    local code, out = dialog(
        "--title "
            .. sq(kind.title .. " / " .. category .. ": " .. state.appset)
            .. " --separate-output --checklist "
            .. sq(text)
            .. box_size(text)
            .. table.concat(items, " ")
    )

    if code ~= 0 then
        return removed
    end

    local chosen = {}
    for id in out:gmatch("[^\r\n]+") do
        chosen[id] = true
    end

    local old = set_copy(k.selected)
    for _, id in ipairs(ids) do
        k.selected[id] = chosen[id] or nil
    end
    for _, name in ipairs(orphans) do
        k.drop[name] = not chosen[name] or nil
    end

    -- the same name selected from more sources
    local conflicts = name_conflicts(k)
    if #conflicts > 0 then
        k.selected = old
        msgbox(
            "Error",
            "Packages of the same name selected from more sources (or local):\n\n"
                .. table.concat(conflicts, "\n")
                .. "\n\nChanges are not applied."
        )
        return removed
    end

    if kind.key == "libs" then
        -- removed libraries still needed by the appset
        local needed = needed_libs(state)
        local still = {}
        for id in pairs(old) do
            if not k.selected[id] then
                local pkg = k.avail[id]
                for _, dep in ipairs({ id, pkg.name, pkg.source .. "/" .. pkg.name }) do
                    if needed[dep] and not dep_satisfied(state, dep) then
                        still[id] = needed[dep]
                    end
                end
            end
        end

        if next(still) then
            local msg = "Removed libraries are needed by the appset:\n\n"
                .. table.concat(libs_lines(still), "\n")
                .. "\n\nRemove them anyway?"
            if yesno("Dependencies", msg, "Remove", "Keep") == 0 then
                for id in pairs(still) do
                    local pkg = k.avail[id]
                    removed[id], removed[pkg.name], removed[pkg.source .. "/" .. pkg.name] = true, true, true
                end
            else
                for id in pairs(still) do
                    k.selected[id] = true
                end
            end
        end
    end

    return removed
end

--------------------------------------------------------------------------------
-- @brief  Menu of categories of packages of kind.
-- @param  state    state
-- @param  kind     kind of packages
-- @return None
--------------------------------------------------------------------------------
local function edit_kind(state, kind)
    local k = state[kind.key]
    local removed = {}
    local default = ALL

    while true do
        local cats = categories(k)
        local stats = {}
        local function stat(cat, id)
            stats[cat] = stats[cat] or { sel = 0, total = 0 }
            stats[cat].total = stats[cat].total + 1
            if k.selected[id] then
                stats[cat].sel = stats[cat].sel + 1
            end
        end
        for id, pkg in pairs(k.avail) do
            for _, c in ipairs(pkg.categories) do
                stat(c, id)
            end
            stat(ALL, id)
        end

        local items = {}
        local function item(cat)
            local s = stats[cat] or { sel = 0, total = 0 }
            items[#items + 1] = sq(cat) .. " " .. sq(string.format("%d / %d selected", s.sel, s.total))
        end
        item(ALL)
        for _, cat in ipairs(cats) do
            item(cat)
        end

        local code, out = dialog(
            "--title "
                .. sq(kind.title .. ": " .. state.appset)
                .. " --cancel-label Back --default-item "
                .. sq(default)
                .. " --menu "
                .. sq("Category of " .. kind.title:lower())
                .. box_size("Category of " .. kind.title:lower())
                .. table.concat(items, " ")
        )

        if code ~= 0 then
            break
        end

        default = out
        for dep in pairs(edit_category(state, kind, out)) do
            removed[dep] = true
        end
    end

    ask_missing(state, removed)
end

--------------------------------------------------------------------------------
-- @brief  Save with confirmation.
-- @param  state    state
-- @return true when there are no unsaved changes
--------------------------------------------------------------------------------
local function ask_save(state)
    local list = changes(state)
    if #list == 0 then
        msgbox("Save", "No changes.")
        return true
    end

    local text = "Changes of " .. state.appset .. ":\n\n" .. table.concat(changes_lines(state, list), "\n")
    if yesno("Save", text, "Save", "Back") ~= 0 then
        return false
    end

    local ok, err = save(state)
    if not ok then
        msgbox("Error", "Unable to save: " .. tostring(err))
        return false
    end

    return true
end

--------------------------------------------------------------------------------
-- @brief  Interactive editor.
-- @param  state    state
-- @return exit code
--------------------------------------------------------------------------------
local function run_tui(state)
    if not os.execute("command -v dialog >/dev/null 2>&1") then
        io.stderr:write("appsetedit: the 'dialog' command is not available\n")
        return 1
    end

    local nlegacy = legacy_count(state)
    if nlegacy > 0 then
        local text = string.format(
            "%d .mk files of the appset use the old format (common/apps, common/libs).\n\n"
                .. "Convert them to packages/dnx?",
            nlegacy
        )
        if yesno("Old format", text, "Convert", "Later") == 0 then
            migrate(state)
        end
    end

    ask_missing(state)

    while true do
        local items = {}
        for _, kind in ipairs(KINDS) do
            local k = state[kind.key]
            local text = string.format("%d selected", count(k.selected))
            if next(k.locals) then
                text = text .. string.format(", %d local", count(k.locals))
            end
            items[#items + 1] = sq(kind.title) .. " " .. sq(text)
        end

        items[#items + 1] = sq("Check") .. " " .. sq("check dependencies of the appset")
        items[#items + 1] = sq("Save") .. " " .. sq(string.format("write changes (%d)", #changes(state)))

        local code, out = dialog(
            "--title "
                .. sq("Appset: " .. state.appset)
                .. " --cancel-label Exit --menu "
                .. sq("Programs and libraries of the appset")
                .. box_size("Programs and libraries of the appset")
                .. table.concat(items, " ")
        )

        if code ~= 0 then
            if #changes(state) == 0 then
                return 0
            end

            local text = "Changes of the appset are not saved:\n\n"
                .. table.concat(changes_lines(state, changes(state)), "\n")
            local c = yesno("Exit", text, "Save", "Discard")
            if c == 0 then
                if ask_save(state) then
                    return 0
                end
            elseif c == 1 then
                return 0
            end
        elseif out == "Check" then
            local errors, notes = check(state)
            local text
            if #errors > 0 then
                text = "Errors:\n" .. table.concat(errors, "\n") .. "\n\n"
            else
                text = "No errors.\n\n"
            end
            if #notes > 0 then
                text = text .. "Notes:\n" .. table.concat(notes, "\n")
            end
            msgbox("Check", text)
        elseif out == "Save" then
            ask_save(state)
        else
            for _, kind in ipairs(KINDS) do
                if out == kind.title then
                    edit_kind(state, kind)
                end
            end
        end
    end
end

--------------------------------------------------------------------------------
-- @brief  Command line changes.
-- @param  state    state
-- @param  opts     options
-- @return exit code
--------------------------------------------------------------------------------
local function run_cli(state, opts)
    local P, L = state.programs, state.libs
    local status = 0

    local function err(msg)
        io.stderr:write("appsetedit: " .. msg .. "\n")
        status = 1
    end

    local function apply(k, refs, value)
        for _, ref in ipairs(refs) do
            local pkg, e = find_pkg(k, ref)
            if pkg == nil and not value then
                -- name in more sources: the one of the appset
                for _, p in ipairs(k.byname[ref] or {}) do
                    if k.selected[p.id] then
                        pkg = p
                    end
                end
            end
            if not value and k.orphans[ref] and not (pkg and k.selected[pkg.id]) then
                k.drop[ref] = true
            elseif pkg == nil then
                if not value and k.locals[ref] then
                    err("local package is not changed: " .. ref)
                else
                    err(e)
                end
            elseif not value and not k.selected[pkg.id] then
                err("not in the appset: " .. ref)
            else
                k.selected[pkg.id] = value or nil
            end
        end
    end

    if opts.migrate then
        migrate(state)
    end

    apply(P, opts.remove_prog, false)
    apply(L, opts.remove_lib, false)
    apply(P, opts.add_prog, true)
    apply(L, opts.add_lib, true)

    for _, kind in ipairs(KINDS) do
        for _, name in ipairs(name_conflicts(state[kind.key])) do
            err("packages of the same name selected: " .. kind.dir .. "/" .. name)
        end
    end

    if status ~= 0 then
        return status
    end

    -- removed libraries still needed
    local needed = needed_libs(state)
    for _, ref in ipairs(opts.remove_lib) do
        local pkg = find_pkg(L, ref)
        local deps = pkg and { pkg.id, pkg.name, pkg.source .. "/" .. pkg.name } or {}
        for _, dep in ipairs(deps) do
            if needed[dep] and not dep_satisfied(state, dep) and not opts.force then
                err("library is needed by: " .. table.concat(needed[dep].users, ", ") .. ": " .. ref .. " (--force)")
                break
            end
        end
    end

    if status ~= 0 then
        return status
    end

    if opts.deps then
        local _, unknown = add_missing_libs(state)
        if #unknown > 0 then
            io.stderr:write(
                "appsetedit: libraries not found (or in more sources): " .. table.concat(unknown, ", ") .. "\n"
            )
        end
    end

    local list = changes(state)
    for _, line in ipairs(changes_lines(state, list)) do
        print(line)
    end

    if not opts.dry_run and #list > 0 then
        local ok, e = save(state)
        if not ok then
            io.stderr:write("appsetedit: " .. tostring(e) .. "\n")
            return 1
        end
    end

    for _, line in ipairs(libs_lines(missing_libs(state))) do
        io.stderr:write("appsetedit: missing library: " .. line .. "\n")
    end

    return 0
end

--------------------------------------------------------------------------------
-- @brief  Parse arguments.
-- @param  args     arguments
-- @return options or nil and error message
--------------------------------------------------------------------------------
local function parse_args(args)
    local opts = {
        add_prog = {},
        remove_prog = {},
        add_lib = {},
        remove_lib = {},
    }

    local lists = {
        ["--add-prog"] = "add_prog",
        ["--remove-prog"] = "remove_prog",
        ["--add-lib"] = "add_lib",
        ["--remove-lib"] = "remove_lib",
    }

    local values = {
        ["-w"] = "workspace",
        ["--workspace"] = "workspace",
        ["-C"] = "category",
        ["--category"] = "category",
    }

    local flags = {
        ["-l"] = "list",
        ["--list"] = "list",
        ["-a"] = "available",
        ["--available"] = "available",
        ["-c"] = "check",
        ["--check"] = "check",
        ["-d"] = "deps",
        ["--deps"] = "deps",
        ["-f"] = "force",
        ["--force"] = "force",
        ["-m"] = "migrate",
        ["--migrate"] = "migrate",
        ["-n"] = "dry_run",
        ["--dry-run"] = "dry_run",
        ["-h"] = "help",
        ["--help"] = "help",
    }

    local i = 1
    while i <= #args do
        local a = args[i]
        if lists[a] or values[a] then
            i = i + 1
            if args[i] == nil then
                return nil, "missing value of " .. a
            end
            if lists[a] then
                for _, n in ipairs(split_list(args[i])) do
                    table.insert(opts[lists[a]], n)
                end
            else
                opts[values[a]] = args[i]
            end
        elseif flags[a] then
            opts[flags[a]] = true
        elseif a:sub(1, 1) == "-" then
            return nil, "unknown option: " .. a
        elseif opts.appset == nil then
            opts.appset = a
        else
            return nil, "too many arguments: " .. a
        end
        i = i + 1
    end

    return opts, nil
end

--==============================================================================
-- MAIN
--==============================================================================
local function main(args)
    local opts, err = parse_args(args)
    if opts == nil then
        io.stderr:write("appsetedit: " .. err .. "\n\n" .. USAGE)
        return 1
    end

    if opts.help then
        io.write(USAGE)
        return 0
    end

    local state = {
        ws = opts.workspace or (dirname(arg and arg[0] or "tools/appset/appsetedit.lua") .. "/../.."),
        warnings = {},
    }

    local ok
    ok, err = scan_packages(state)
    if not ok then
        io.stderr:write("appsetedit: " .. err .. "\n")
        return 1
    end

    if opts.appset == nil then
        if opts.available then
            print_available(state, opts.category)
            return 0
        end
        io.stderr:write(USAGE)
        return 1
    end

    state.appset = opts.appset:gsub("/+$", "")
    ok, err = scan_appset(state)
    if not ok then
        io.stderr:write("appsetedit: " .. err .. "\n")
        return 1
    end

    local cli = opts.deps
        or opts.migrate
        or #opts.add_prog > 0
        or #opts.remove_prog > 0
        or #opts.add_lib > 0
        or #opts.remove_lib > 0

    if cli then
        local status = run_cli(state, opts)
        if status ~= 0 then
            return status
        end
    end

    if opts.list then
        print_list(state, opts.category)
    end

    if opts.available then
        print_available(state, opts.category)
    end

    if opts.check then
        local errors, notes = check(state)
        for _, n in ipairs(notes) do
            print("note: " .. n)
        end
        for _, e in ipairs(errors) do
            io.stderr:write("error: " .. e .. "\n")
        end
        if #errors > 0 then
            return 1
        end
    end

    if cli or opts.list or opts.available or opts.check then
        return 0
    end

    return run_tui(state)
end

os.exit(main(arg or {}))
