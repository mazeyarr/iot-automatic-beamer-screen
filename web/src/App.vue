<script setup>
import { ref, computed, onBeforeUnmount } from 'vue'
import { Bluetooth, BluetoothConnected, ChevronDown, ChevronUp, CircleStop, RotateCcw, Activity, Radio, MonitorUp, ShieldAlert, Unplug, Save, Settings2, Wrench } from 'lucide-vue-next'
import Button from './components/ui/Button.vue'
import BeamerScreen from './components/BeamerScreen.vue'
import { serviceId, serialId, fieldsFromLine, numberField, createSecureFrame } from './beamerProtocol.js'

// Apparaatstatus en configuratie komen uitsluitend uit BEAMER|1| regels.
const connected = ref(false), connecting = ref(false), busy = ref(false)
const deviceName = ref('Geen apparaat'), currentState = ref('Onbekend'), lastResult = ref('Nog geen status ontvangen.')
const problem = ref(''), notificationAvailable = ref(false)
const password = ref(''), unlocked = ref(false)
const magnetCount = ref(5), travelDegrees = ref(360), travelPulses = ref(5), travelMode = ref('degrees'), targetPulses = ref(0), position = ref(0)
const positionKnown = ref(false)
const magnetCalibrated = ref(false), magnetPeriod = ref(0), magnetWidth = ref(0), magnetGap = ref(0)
let encryptionKey = null
let device, characteristic, listener, pending = '', decoder = new TextDecoder()
let serialPort, serialReader
let usbReadTask
const connectionType = ref(''), stateReceived = ref(false)
const supported = computed(() => typeof navigator !== 'undefined' && !!navigator.bluetooth)
const serialSupported = computed(() => typeof navigator !== 'undefined' && !!navigator.serial)
const liveAvailable = computed(() => connectionType.value === 'usb' || notificationAvailable.value)
const atZero = computed(() => currentState.value === 'READY')
const stateLabels = {
  UNINITIALIZED: 'Nulpositie nog onbekend', HOMING: 'Nulpositie zoeken', RELEASING_SWITCH: 'Eindschakelaar vrijgeven',
  READY: 'Gereed op nulpositie', EXTENDING: 'Scherm rolt uit', EXTENDED: 'Volledig uitgerold',
  RETRACTING: 'Scherm rolt op', MAGNET_CALIBRATING: 'Magneetkalibratie loopt',
  ERROR_NO_HALL_PULSE: 'Geen Hall-puls', ERROR_MOVE_TIMEOUT: 'Beweging duurde te lang',
  ERROR_LIMIT_WIRING: 'Eindschakelaarbedrading ongeldig', ERROR_HOME_PULSES: 'Te veel pulsen tijdens nulzoeken',
  ERROR_LIMIT_UNEXPECTED: 'Eindschakelaar onverwacht actief', ERROR_CALIBRATION_INCOMPLETE: 'Kalibratie onvolledig',
  ERROR_CALIBRATION_STORAGE: 'Kalibratie opslaan mislukt', ERROR_MANUAL_STOP: 'Handmatige stop'
}
const stateLabel = computed(() => {
  const label = stateLabels[currentState.value] || currentState.value
  return currentState.value.startsWith('ERROR_') ? 'Fout: ' + label : label
})

// Regels kunnen in willekeurige BLE- of USB-fragmenten aankomen.
function handleLine(line) {
  if (line.startsWith('BEAMER|1|STATE|')) {
    const fields = fieldsFromLine(line)
    currentState.value = fields.state || currentState.value
    stateReceived.value = true
    position.value = numberField(fields, 'position', position.value)
    positionKnown.value = fields.position_known === '1'
    magnetCount.value = numberField(fields, 'magnets', magnetCount.value)
    travelMode.value = fields.travel_mode || 'degrees'
    if (travelMode.value === 'degrees') travelDegrees.value = numberField(fields, 'travel_degrees', travelDegrees.value)
    travelPulses.value = numberField(fields, 'travel_pulses', travelPulses.value)
    targetPulses.value = numberField(fields, 'target_pulses', targetPulses.value)
    magnetCalibrated.value = fields.magnet_calibrated === '1'
    magnetPeriod.value = numberField(fields, 'magnet_period_ms', magnetPeriod.value)
    magnetWidth.value = numberField(fields, 'magnet_width_ms', magnetWidth.value)
    magnetGap.value = numberField(fields, 'magnet_gap_ms', magnetGap.value)
    lastResult.value = fields.event === 'query' ? 'Actuele status bijgewerkt.' : stateLabel.value
  } else if (line.startsWith('BEAMER|1|ACK|')) {
    lastResult.value = 'Opdracht ' + (fieldsFromLine(line).command || '') + ' is geaccepteerd.'
  } else if (line.startsWith('BEAMER|1|NACK|')) {
    const fields = fieldsFromLine(line)
    lastResult.value = 'Opdracht niet uitgevoerd (' + (fields.reason || 'onbekende reden') + ').'
  } else if (line.startsWith('BEAMER|1|CALIBRATION|')) {
    const fields = fieldsFromLine(line)
    lastResult.value = fields.phase === 'saved' ? 'Magneetkalibratie opgeslagen; nulpositie wordt opnieuw gezocht.' :
      fields.phase === 'magnet' ? `Magneet ${fields.magnets_seen} van ${fields.magnets_required} gemeten.` : 'Magneetkalibratie loopt.'
  } else if (line.startsWith('BEAMER|1|DIAGNOSTIC|')) {
    lastResult.value = 'Retourkanaal ontvangen.'
  }
}
function receiveBytes(value) {
  pending += decoder.decode(value, { stream: true })
  const lines = pending.split(/\r?\n/); pending = lines.pop().slice(-1024)
  for (const line of lines) if (line.trim()) handleLine(line.trim())
}
function handleData(event) {
  const value = event.target.value
  receiveBytes(new Uint8Array(value.buffer, value.byteOffset, value.byteLength))
}
function disconnected() {
  lock(); connected.value = false; characteristic = undefined; notificationAvailable.value = false
  connectionType.value = ''; stateReceived.value = false; positionKnown.value = false; currentState.value = 'Onbekend'
  lastResult.value = 'Verbinding verbroken.'
}
// Web Bluetooth ontvangt live regels alleen als DFB1 notificaties accepteert.
async function connect(knownDevice = null, showAll = false) {
  if (!supported.value || connecting.value) return
  problem.value = ''; connecting.value = true
  try {
    device = knownDevice || await navigator.bluetooth.requestDevice(showAll ? { acceptAllDevices: true, optionalServices: [serviceId] } : { filters: [{ namePrefix: 'Bioscoop' }], optionalServices: [serviceId] })
    device.addEventListener('gattserverdisconnected', disconnected)
    const server = await device.gatt.connect()
    const service = await server.getPrimaryService(serviceId)
    characteristic = await service.getCharacteristic(serialId)
    deviceName.value = device.name || 'Bluno'; connected.value = true; connectionType.value = 'ble'; pending = ''; decoder = new TextDecoder()
    const props = characteristic.properties
    if (props.notify || props.indicate) {
      listener = handleData; characteristic.addEventListener('characteristicvaluechanged', listener)
      try { await characteristic.startNotifications(); notificationAvailable.value = true }
      catch (error) { problem.value = 'BLE-ontvangst niet beschikbaar (' + (error.message || error.name) + '). Gebruik USB Serial voor live status.' }
    } else problem.value = 'DFB1 biedt geen BLE-statusmeldingen. Gebruik USB Serial voor live status.'
  } catch (error) {
    if (device?.gatt?.connected) device.gatt.disconnect()
    if (error.name !== 'NotFoundError') problem.value = 'Verbinden mislukt: ' + error.message
  } finally { connecting.value = false }
}
// USB Serial geeft dezelfde regels door zonder het defecte BLE-notificatiepad.
async function connectUsb() {
  if (!serialSupported.value || connecting.value) return
  connecting.value = true; problem.value = ''
  try {
    const selectedPort = await navigator.serial.requestPort()
    if (selectedPort.getInfo().usbVendorId === undefined) {
      throw new Error('Dit is geen USB-poort. Kies de poort met cu.usbmodem in de naam.')
    }
    serialPort = selectedPort
    await serialPort.open({ baudRate: 115200 })
    pending = ''; decoder = new TextDecoder()
    deviceName.value = 'USB Serial'; connectionType.value = 'usb'; connected.value = true
    usbReadTask = readUsb()
  } catch (error) {
    if (error.name !== 'NotFoundError') {
      const portBusy = /failed to open serial port/i.test(error.message || '')
      problem.value = portBusy
        ? 'USB-poort kan niet worden geopend. Sluit de Arduino seriële monitor en andere programma’s die de poort gebruiken; kies daarna opnieuw cu.usbmodem.'
        : 'USB verbinden mislukt: ' + error.message
    }
    serialPort = undefined
  } finally { connecting.value = false }
}
async function readUsb() {
  try {
    while (serialPort?.readable) {
      serialReader = serialPort.readable.getReader()
      try {
        while (true) {
          const { value, done } = await serialReader.read()
          if (done) break
          receiveBytes(value)
        }
      } finally { serialReader.releaseLock(); serialReader = undefined }
    }
  } catch (error) {
    if (connectionType.value === 'usb') problem.value = 'USB-ontvangst gestopt: ' + error.message
  } finally {
    if (connectionType.value === 'usb') {
      const failedPort = serialPort
      serialPort = undefined
      disconnected()
      if (failedPort) await failedPort.close().catch(() => {})
    }
  }
}
async function disconnect() {
  if (characteristic && listener) characteristic.removeEventListener('characteristicvaluechanged', listener)
  const port = serialPort
  serialPort = undefined
  device?.gatt?.disconnect(); if (connected.value) disconnected()
  if (serialReader) await serialReader.cancel().catch(() => {})
  if (usbReadTask) await usbReadTask
  usbReadTask = undefined
  if (port) {
    try { await port.close() } catch (_) { /* Poort is mogelijk al gesloten. */ }
  }
}
async function unlock() {
  if (!connected.value || busy.value) return
  if (password.value.length < 16) { problem.value = 'Gebruik een wachtwoord van minimaal 16 tekens.'; return }
  busy.value = true; problem.value = ''
  try {
    const material = await crypto.subtle.importKey('raw', new TextEncoder().encode(password.value), 'PBKDF2', false, ['deriveKey'])
    encryptionKey = await crypto.subtle.deriveKey({ name: 'PBKDF2', hash: 'SHA-256', salt: new TextEncoder().encode('bioscoopscherm-mazeyar-v1'), iterations: 310000 }, material, { name: 'AES-GCM', length: 128 }, false, ['encrypt'])
    unlocked.value = true; lastResult.value = 'Bediening geopend. Vraag de actuele status op.'
  } catch (error) { encryptionKey = null; problem.value = 'Bediening openen mislukt: ' + error.message }
  finally { password.value = ''; busy.value = false }
  if (unlocked.value && liveAvailable.value) send('q', 'Status opvragen')
}
function lock() { encryptionKey = null; unlocked.value = false; password.value = '' }
async function send(command, label, value = null) {
  if (!connected.value || busy.value || !encryptionKey) return
  busy.value = true; problem.value = ''
  try {
    const bytes = await createSecureFrame(encryptionKey, command, value)
    const sendingResult = label + ' wordt verzonden…'
    lastResult.value = sendingResult
    if (connectionType.value === 'usb') {
      const writer = serialPort.writable.getWriter()
      try { await writer.write(bytes) } finally { writer.releaseLock() }
    } else {
      for (let index = 0; index < bytes.length; index += 16) {
        const chunk = bytes.slice(index, index + 16)
        if (characteristic.properties.write && characteristic.writeValueWithResponse) await characteristic.writeValueWithResponse(chunk)
        else if (characteristic.properties.writeWithoutResponse && characteristic.writeValueWithoutResponse) await characteristic.writeValueWithoutResponse(chunk)
        else throw new Error('De karakteristiek ondersteunt geen schrijven.')
        await new Promise(resolve => setTimeout(resolve, 40))
      }
    }
    if (lastResult.value === sendingResult) lastResult.value = label + (liveAvailable.value ? ' verzonden; wacht op bevestiging.' : ' verzonden; bevestiging niet beschikbaar via BLE.')
  } catch (error) { problem.value = 'Versturen mislukt: ' + error.message }
  finally { busy.value = false }
}
function saveMagnetCount() {
  const value = Number(magnetCount.value)
  if (!Number.isInteger(value) || value < 2 || value > 32) { problem.value = 'Kies tussen 2 en 32 magneten.'; return }
  send('m', 'Aantal magneten opslaan', value)
}
function saveTravelDegrees() {
  const value = Number(travelDegrees.value)
  if (!Number.isInteger(value) || value < 1 || value > 3600) { problem.value = 'Kies een uitrolhoek tussen 1 en 3600 graden.'; return }
  send('d', 'Uitrolhoek opslaan', value)
}
function saveTravelPulses() {
  const value = Number(travelPulses.value)
  if (!Number.isInteger(value) || value < 1 || value > 320) { problem.value = 'Kies tussen 1 en 320 Hall-pulsen.'; return }
  send('t', 'Hall-pulsdoel opslaan', value)
}
onBeforeUnmount(disconnect)
</script>

<template>
  <div class="shell">
    <header>
      <div class="brand">
        <div class="brand-icon">
          <MonitorUp :size="21" />
        </div>
        <div>
          <strong>
            Bioscoopscherm van Mazeyar
          </strong>
          <span>
            SCHERMBEDIENING
          </span>
        </div>
      </div>
      <div class="header-status">
        <span :class="['dot', { online: connected }]">
        </span>
        {{ connected ? 'Verbonden' : 'Niet verbonden' }}
      </div>
    </header>
    <main>
      <div class="intro">
        <div>
          <div class="eyebrow">
            <span>
            </span>
            BIOSCOOPSCHERM VAN MAZEYAR
          </div>
          <h1>
            Rustige,
            <em>
              zekere
            </em>
            <br>
            bediening.
          </h1>
          <p>
            De Beetle bewaakt de mechaniek. De schermanimatie volgt ontvangen positiegegevens; zonder retourkanaal toont ze een voorbeeld.
          </p>
        </div>
        <BeamerScreen :state="currentState" :position="position" :target="targetPulses" :live="liveAvailable && stateReceived" :position-known="positionKnown" />
      </div>
      <div class="notice">
        <ShieldAlert :size="20" />
        <div>
          <strong>
            Motor is ingeschakeld in de firmware
          </strong>
          <p>
            Test nieuwe kalibraties zonder belasting of met toezicht. Een foutstop vereist daarna expliciet herstel en een nieuwe nulpositie.
          </p>
        </div>
      </div>
      <div v-if="!supported" class="notice warn">
        <Bluetooth :size="20"/>
        <div>
          <strong>
            Bluetooth niet beschikbaar
          </strong>
          <p>
            Gebruik een browser met Web Bluetooth, zoals Chrome op desktop, of een geschikte iOS-extensie.
          </p>
        </div>
      </div>
      <div v-if="problem" class="notice error" role="alert">
        {{ problem }}
      </div>
      <section v-if="connected && !unlocked" class="card access-card">
        <div>
          <span class="kicker">
            BEVEILIGDE TOEGANG
          </span>
          <h2>
            Bediening openen
          </h2>
          <p class="card-copy">
            Voer het apparaatwachtwoord in. Alle opdrachten, inclusief kalibratie en statusopvragen, worden versleuteld verzonden.
          </p>
        </div>
        <form @submit.prevent="unlock" class="login-form">
          <input v-model="password" type="password" autocomplete="current-password" minlength="16" placeholder="Wachtwoord" aria-label="Wachtwoord" required/>
          <Button type="submit" :disabled="busy">
            Open bediening
          </Button>
        </form>
      </section>
      <div class="grid control-grid">
        <section class="card connection">
          <div class="section-heading">
            <div>
              <span class="kicker">
                VERBINDING
              </span>
              <h2>
                Je apparaat
              </h2>
            </div>
            <div class="icon-box">
              <Bluetooth :size="20" />
            </div>
          </div>
          <div class="device">
            <div class="device-icon">
              <Radio :size="22" />
            </div>
            <div>
              <strong>
                Bioscoopscherm
              </strong>
              <span>
                {{ connected ? (connectionType === 'usb' ? 'USB: ' : 'Bluetooth: ') + deviceName : 'Klaar om te verbinden' }}
              </span>
            </div>
            <span :class="['dot', { online: connected }]">
            </span>
          </div>
          <Button v-if="!connected" class="full" :disabled="!supported || connecting" @click="connect(null, false)">
            <BluetoothConnected :size="17"/>
            {{ connecting ? 'Verbinden…' : 'Verbind via Bluetooth' }}
          </Button>
          <Button v-if="!connected" variant="secondary" class="full" :disabled="!serialSupported || connecting" @click="connectUsb">
            Verbind via USB Serial
          </Button>
          <Button v-if="connected" variant="secondary" class="full" @click="disconnect">
            <Unplug :size="17"/>
            Verbinding verbreken
          </Button>
          <Button v-if="!connected" variant="ghost" class="full" :disabled="!supported || connecting" @click="connect(null, true)">
            Ander apparaat kiezen
          </Button>
          <p v-if="connected" class="hint">
            {{ liveAvailable ? 'Live retourkanaal beschikbaar.' : 'BLE-commando’s werken; live status is niet beschikbaar. Gebruik USB Serial.' }}
          </p>
        </section>
        <section v-if="unlocked" class="card status-card">
          <div class="section-heading">
            <div>
              <span class="kicker">
                ACTUELE STATUS
              </span>
              <h2>
                {{ stateLabel }}
              </h2>
            </div>
            <div class="icon-box">
              <Activity :size="20" />
            </div>
          </div>
          <div class="status-result">
            {{ lastResult }}
          </div>
          <dl class="status-facts">
            <div>
              <dt>
                Positie
              </dt>
              <dd>
                {{ positionKnown && stateReceived ? position + ' / ' + targetPulses + ' Hall-pulsen' : 'Onbekend' }}
              </dd>
            </div>
            <div>
              <dt>
                Magneetkalibratie
              </dt>
              <dd>
                {{ stateReceived ? (magnetCalibrated ? 'Opgeslagen' : 'Nog niet uitgevoerd') : 'Onbekend' }}
              </dd>
            </div>
          </dl>
          <Button variant="ghost" :disabled="busy || !liveAvailable" @click="send('q', 'Status opvragen')">
            Status vernieuwen
          </Button>
        </section>
        <section v-if="unlocked" class="card controls functional-card">
          <div class="section-heading">
            <div>
              <span class="kicker">
                DAGELIJKSE BEDIENING
              </span>
              <h2>
                Scherm bewegen
              </h2>
            </div>
            <div class="icon-box">
              <MonitorUp :size="20" />
            </div>
          </div>
          <p class="card-copy">
            Uitrollen volgt het ingestelde aantal Hall-pulsen. Stoppen brengt het systeem bewust in een veilige foutstop.
          </p>
          <div class="actions">
            <Button :disabled="busy" @click="send('e', 'Uitrollen')">
              <ChevronDown :size="20"/>
              Uitrollen
            </Button>
            <Button variant="secondary" :disabled="busy" @click="send('r', 'Oprollen')">
              <ChevronUp :size="20"/>
              Oprollen
            </Button>
          </div>
          <div class="secondary-actions">
            <Button variant="ghost" :disabled="busy" @click="send('h', 'Nulpositie zoeken')">
              <RotateCcw :size="16"/>
              Nulpositie
            </Button>
            <Button variant="danger" :disabled="busy" @click="send('s', 'Veilige stop')">
              <CircleStop :size="16"/>
              Stop
            </Button>
            <Button variant="ghost" :disabled="busy" @click="send('c', 'Fout wissen')">
              Herstel foutstop
            </Button>
          </div>
        </section>
        <section v-if="unlocked" class="card calibration-card">
          <div class="section-heading">
            <div>
              <span class="kicker">
                KALIBRATIE
              </span>
              <h2>
                Mechaniek instellen
              </h2>
            </div>
            <div class="icon-box">
              <Settings2 :size="20" />
            </div>
          </div>
          <p class="card-copy">
            Wijzig instellingen op nulpositie. De Beetle bewaart ze in EEPROM.
          </p>
          <div class="calibration-step">
            <strong>
              1. Magneetpatroon
            </strong>
            <label>
              Aantal magneten per omwenteling
              <input v-model.number="magnetCount" type="number" min="2" max="32" :disabled="busy || !atZero"/>
            </label>
            <Button variant="secondary" :disabled="busy || !atZero" @click="saveMagnetCount">
              <Save :size="16"/>
              Aantal opslaan
            </Button>
            <Button :disabled="busy" @click="send('k', 'Magneetkalibratie starten')">
              <RotateCcw :size="16"/>
              Magneetkalibratie starten
            </Button>
            <p>
              Vanaf de fysieke nulpositie meet de Beetle {{ magnetCount || 5 }} nieuwe magneetpulsen, de afstand en de signaalbreedte. Daarna zoekt hij opnieuw nul.
            </p>
          </div>
          <div class="calibration-step">
            <strong>
              2. Uitrolafstand configuratie
            </strong>
            <fieldset class="travel-options">
              <legend>
                Kies de eenheid
              </legend>
              <label>
                <input v-model="travelMode" type="radio" value="degrees">
                Totale aantal graden
              </label>
              <label>
                <input v-model="travelMode" type="radio" value="pulses">
                Aantal getelde magneten
              </label>
            </fieldset>
            <template v-if="travelMode === 'degrees'">
              <label>
                Uitrolhoek in graden
                <input v-model.number="travelDegrees" type="number" min="1" max="3600" :disabled="busy || !atZero"/>
              </label>
              <Button variant="secondary" :disabled="busy || !atZero" @click="saveTravelDegrees">
                <Save :size="16"/>
                Graden opslaan
              </Button>
            </template>
            <template v-else>
              <label>
                Aantal Hall-pulsen
                <input v-model.number="travelPulses" type="number" min="1" max="320" :disabled="busy || !atZero"/>
              </label>
              <Button variant="secondary" :disabled="busy || !atZero" @click="saveTravelPulses">
                <Save :size="16"/>
                Pulsen opslaan
              </Button>
            </template>
            <p v-if="travelMode === 'degrees'">
              Bij {{ magnetCount || 5 }} magneten geeft {{ travelDegrees || 360 }}° een doel van {{ Math.max(1, Math.round((magnetCount || 5) * (travelDegrees || 360) / 360)) }} Hall-pulsen.
            </p>
            <p v-else>
              Een doel van {{ travelPulses || 1 }} pulsen met {{ magnetCount || 5 }} magneten per omwenteling is {{ ((travelPulses || 1) / (magnetCount || 5)).toFixed(1) }} omwentelingen.
            </p>
          </div>
          <p v-if="!atZero" class="calibration-warning">
            Zoek eerst de nulpositie om instellingen te wijzigen. Magneetkalibratie kan direct starten; de Beetle zoekt dan zelf nul.
          </p>
        </section>
      </div>
      <section v-if="unlocked" class="debug-section">
        <details>
          <summary>
            <Wrench :size="16"/>
            Diagnostiek voor installatie
          </summary>
          <div class="debug-content">
            <p>
              Deze tests zijn bewust gescheiden van de normale schermbediening. Ze veranderen geen blijvende mechanische configuratie.
            </p>
            <div class="secondary-actions">
              <Button variant="ghost" :disabled="busy" @click="send('p', 'Retourtest')">
                Test retourkanaal
              </Button>
              <Button variant="ghost" :disabled="busy" @click="send('1', 'Rode ledtest')">
                Rode led
              </Button>
              <Button variant="ghost" :disabled="busy" @click="send('2', 'Groene ledtest')">
                Groene led
              </Button>
              <Button variant="ghost" :disabled="busy" @click="send('3', 'Blauwe ledtest')">
                Blauwe led
              </Button>
            </div>
            <dl class="debug-facts">
              <div>
                <dt>
                  Gemiddelde magneetperiode
                </dt>
                <dd>
                  {{ magnetPeriod || '—' }} ms
                </dd>
              </div>
              <div>
                <dt>
                  Gemiddelde signaalbreedte
                </dt>
                <dd>
                  {{ magnetWidth || '—' }} ms
                </dd>
              </div>
              <div>
                <dt>
                  Gemiddelde tussentijd
                </dt>
                <dd>
                  {{ magnetGap || '—' }} ms
                </dd>
              </div>
            </dl>
          </div>
        </details>
      </section>
    </main>
    <footer>
      <span>
        BIOSCOOPSCHERM VAN MAZEYAR
      </span>
      <span>
        ONTWORPEN VOOR EEN RUSTIGE KIJKAVOND
      </span>
    </footer>
  </div>
</template>
