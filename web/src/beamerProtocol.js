export const serviceId = '0000dfb0-0000-1000-8000-00805f9b34fb'
export const serialId = '0000dfb1-0000-1000-8000-00805f9b34fb'

// Veldvolgorde mag groeien zonder bestaande clients te breken.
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

// Hetzelfde AES-GCM-frame wordt via BLE en USB verstuurd.
export async function createSecureFrame(key, command, value = null) {
  const previous = BigInt(localStorage.getItem('beamer-sequence-v1') || '0')
  const now = BigInt(Date.now())
  const sequence = now > previous ? now : previous + 1n
  localStorage.setItem('beamer-sequence-v1', sequence.toString())

  const hasValue = Number.isInteger(value)
  const plain = new Uint8Array(hasValue ? 11 : 9)
  new DataView(plain.buffer).setBigUint64(0, sequence)
  plain[8] = command.charCodeAt(0)
  if (hasValue) new DataView(plain.buffer).setUint16(9, value)

  const iv = crypto.getRandomValues(new Uint8Array(12))
  const encrypted = new Uint8Array(await crypto.subtle.encrypt({ name: 'AES-GCM', iv, tagLength: 128 }, key, plain))
  const packet = new Uint8Array(iv.length + encrypted.length)
  packet.set(iv)
  packet.set(encrypted, iv.length)
  const hex = Array.from(packet, item => item.toString(16).padStart(2, '0')).join('')
  return new TextEncoder().encode('!' + hex + '\n')
}
