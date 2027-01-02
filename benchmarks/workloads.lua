local function sumRange(n)
    local total = 0
    for i = 1, n do total = total + i end
    return total
end

local function fib(n)
    if n < 2 then return n end
    return fib(n - 1) + fib(n - 2)
end

local function arrays()
    local values = {}
    for i = 1, 100000 do values[#values + 1] = i end
    local total = 0
    for i = 1, 100000 do total = total + values[i] end
    return total
end

local function dictionaries()
    local map, keys = {}, {}
    for i = 0, 999 do
        local key = "k" .. tostring(i)
        keys[#keys + 1] = key
        map[key] = i
    end
    local total = 0
    for i = 0, 199999 do total = total + map[keys[(i % 1000) + 1]] end
    return total
end

local function strings()
    local parts = {}
    for i = 1, 100000 do parts[#parts + 1] = tostring(i) end
    return #table.concat(parts, ",")
end

local Counter = {}
Counter.__index = Counter
function Counter:add(n)
    self.value = self.value + n
end

local function methods()
    local counter = setmetatable({value = 0}, Counter)
    for i = 1, 100000 do counter:add(i) end
    return counter.value
end

local cases = {
    startup = function() return 0 end,
    arithmetic = function() return sumRange(1000000) end,
    recursion = function() return fib(26) end,
    arrays = arrays,
    dictionaries = dictionaries,
    strings = strings,
    methods = methods,
    serial = function() return sumRange(250000) + sumRange(250000) + sumRange(250000) + sumRange(250000) end,
}
print(cases[arg[1]]())
