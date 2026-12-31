local Destination = {}

local function directional_tag(way, is_forward, tag)
  local suffix = is_forward and ':forward' or ':backward'
  return way:get_value_by_key(tag .. suffix) or way:get_value_by_key(tag)
end

function Destination.get_directional_tag(way, is_forward, tag)
  local value = directional_tag(way, is_forward, tag)
  if value then
    return value:gsub(';', ', ')
  end
end

function Destination.get_destination(way, is_forward, result)
  local ref = directional_tag(way, is_forward, 'destination:ref')
  local dest = directional_tag(way, is_forward, 'destination')
  local street = directional_tag(way, is_forward, 'destination:street')

  -- Keep the original list separators. A comma can be part of a place name.
  if result then
    result.destination_names = dest or street or ''
    result.destination_refs = ref or ''
    result.destination_refs_to = directional_tag(way, is_forward, 'destination:ref:to') or ''
    result.destination_names_to = directional_tag(way, is_forward, 'destination:to') or ''
  end

  -- Preserve the display text used by existing clients.
  local text = ref and dest and (ref .. ': ' .. dest) or ref or dest or street or ''
  return (text:gsub(';', ', '))
end

return Destination
