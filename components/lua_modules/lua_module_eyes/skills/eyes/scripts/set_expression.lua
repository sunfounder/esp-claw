-- Set a timed eye expression for the eyes home widget.
local eyes = require("eyes")
local args = args or {}
local expression = args.expression
if type(expression) ~= "string" then
  return nil, "expression is required; valid names are listed by the eyes skill"
end
if expression == "auto" then
  return eyes.auto()
end
local hold_ms = tonumber(args.hold_ms) or 4000
if expression == "" then
  return nil, "expression must not be empty"
end
local ok, err = eyes.set(expression, hold_ms)
if not ok then
  return nil, err
end
return { ok = true, expression = expression, hold_ms = hold_ms }