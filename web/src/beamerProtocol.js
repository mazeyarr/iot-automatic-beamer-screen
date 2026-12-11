// Velden in de tekstregels van de ESP32.
export function fieldsFromLine(line) {
  const fields = {}
  for (const part of line.split('|').slice(3)) {
    const separator = part.indexOf('=')
    if (separator > 0) fields[part.slice(0, separator)] = part.slice(separator + 1)
  }
  return fields
}

export function numberField(fields, key, fallback) {
  if (!(key in fields) || fields[key] === '') return fallback
  const value = Number(fields[key])
  return Number.isFinite(value) ? value : fallback
}
