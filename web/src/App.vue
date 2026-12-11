<script setup>
import { ref, computed, onBeforeUnmount, onMounted } from 'vue'
import { Wifi, ChevronDown, ChevronUp, CircleStop, RotateCcw, Activity, Radio, MonitorUp, ShieldAlert, Unplug, Save, Settings2, Wrench } from 'lucide-vue-next'
import Button from './components/ui/Button.vue'
import BeamerScreen from './components/BeamerScreen.vue'
import { fieldsFromLine, numberField } from './beamerProtocol.js'

// Apparaatstatus en configuratie komen uitsluitend uit BEAMER|1| regels.
const connected = ref(false), connecting = ref(false), busy = ref(false)
const deviceName = ref('Geen apparaat'), currentState = ref('Onbekend'), lastResult = ref('Nog geen status ontvangen.')
const problem = ref('')
const username = ref(''), password = ref(''), remember = ref(false)
let sessionToken = sessionStorage.getItem('beamerSession') || localStorage.getItem('beamerSession') || ''
const otaCode = ref(''), otaError = ref(''), otaLoading = ref(false)
const magnetCount = ref(5), travelDegrees = ref(360), travelPulses = ref(5), travelMode = ref('degrees'), targetPulses = ref(0), position = ref(0)
const positionKnown = ref(false), magnetDiagnostic = ref(false), hallActive = ref(false), limitState = ref('INVALID')
const magnetCalibrated = ref(false), magnetPeriod = ref(0), magnetWidth = ref(0), magnetGap = ref(0)
// Lokale formulierinvoer blijft staan tot de ESP32 het opslaan bevestigt.
const magnetCountEdited = ref(false), travelEdited = ref(false)
let pollTimer, polling = false, commandGeneration = 0
const stateReceived = ref(false)
const liveAvailable = computed(() => connected.value)
const atZero = computed(() => currentState.value === 'READY')
const stateLabels = {
  UNINITIALIZED: 'Nulpositie nog onbekend', HOMING: 'Nulpositie zoeken', RELEASING_SWITCH: 'Eindschakelaar vrijgeven',
  READY: 'Gereed op nulpositie', PAUSED: 'Gestopt op tussenpositie', EXTENDING: 'Scherm rolt uit', EXTENDED: 'Volledig uitgerold',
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

// De ESP32 geeft bij elke aanvraag complete BEAMER-regels terug.
function handleLine(line) {
  if (line.startsWith('BEAMER|1|STATE|')) {
    const fields = fieldsFromLine(line)
    currentState.value = fields.state || currentState.value
    stateReceived.value = true
    position.value = numberField(fields, 'position', position.value)
    positionKnown.value = fields.position_known === '1'
    magnetDiagnostic.value = fields.magnet_diagnostic === '1'
    hallActive.value = fields.hall_active === '1'
    limitState.value = fields.limit || 'INVALID'
    if (!magnetCountEdited.value) magnetCount.value = numberField(fields, 'magnets', magnetCount.value)
    if (!travelEdited.value) {
      travelMode.value = fields.travel_mode || 'degrees'
      if (travelMode.value === 'degrees') travelDegrees.value = numberField(fields, 'travel_degrees', travelDegrees.value)
      travelPulses.value = numberField(fields, 'travel_pulses', travelPulses.value)
    }
    targetPulses.value = numberField(fields, 'target_pulses', targetPulses.value)
    magnetCalibrated.value = fields.magnet_calibrated === '1'
    magnetPeriod.value = numberField(fields, 'magnet_period_ms', magnetPeriod.value)
    magnetWidth.value = numberField(fields, 'magnet_width_ms', magnetWidth.value)
    magnetGap.value = numberField(fields, 'magnet_gap_ms', magnetGap.value)
    if (currentState.value === 'MAGNET_CALIBRATING') {
      lastResult.value = `Magneet ${fields.magnets_seen || 0} van ${magnetCount.value} gemeten.`
    } else if (fields.event !== 'query') lastResult.value = stateLabel.value
  } else if (line.startsWith('BEAMER|1|ACK|')) {
    lastResult.value = 'Opdracht ' + (fieldsFromLine(line).command || '') + ' is geaccepteerd.'
  } else if (line.startsWith('BEAMER|1|NACK|')) {
    const fields = fieldsFromLine(line)
    lastResult.value = 'Opdracht niet uitgevoerd (' + (fields.reason || 'onbekende reden') + ').'
  } else if (line.startsWith('BEAMER|1|DIAGNOSTIC|')) {
    lastResult.value = 'Retourkanaal ontvangen.'
  }
}
function handleResponse(body) {
  for (const line of body.split(/\r?\n/)) if (line.startsWith('BEAMER|1|')) handleLine(line.trim())
}
async function request(path, options = {}) {
  const headers = new Headers(options.headers || {})
  if (sessionToken) headers.set('Authorization', 'Bearer ' + sessionToken)
  const response = await fetch(path, { ...options, headers, signal: AbortSignal.timeout(path === '/api/login' ? 20000 : 3000) })
  const body = await response.text()
  if (!response.ok) {
    const error = new Error(`HTTP ${response.status}: ${body.trim()}`)
    error.status = response.status
    throw error
  }
  return body
}
async function refreshState() {
  if (!connected.value || busy.value || polling) return
  polling = true
  const generation = commandGeneration
  try {
    const response = await request('/api/state')
    if (generation === commandGeneration) handleResponse(response)
  }
  catch (error) { problem.value = 'Wifi-verbinding verloren: ' + error.message; disconnect() }
  finally { polling = false }
}
async function connect() {
  if (connecting.value) return
  connecting.value = true; problem.value = ''
  try {
    if (!sessionToken) {
      const body = new URLSearchParams({ username: username.value, password: password.value, remember: remember.value ? '1' : '0' })
      sessionToken = (await request('/api/login', { method: 'POST', headers: { 'X-Beamer-UI': '1' }, body })).trim()
      password.value = ''
      ;(remember.value ? localStorage : sessionStorage).setItem('beamerSession', sessionToken)
    }
    stateReceived.value = false
    handleResponse(await request('/api/state'))
    if (!stateReceived.value) throw new Error('Geen geldig statusantwoord van de ESP32.')
    deviceName.value = location.host
    connected.value = true
    lastResult.value = 'Actuele status ontvangen.'
    pollTimer = setInterval(refreshState, 1000)
  } catch (error) {
    if (error.status === 401 && sessionToken) clearSession()
    problem.value = 'Verbinden mislukt: ' + error.message
  }
  finally { connecting.value = false }
}
function clearSession() {
  sessionToken = ''
  sessionStorage.removeItem('beamerSession')
  localStorage.removeItem('beamerSession')
}
async function logout() {
  if (!sessionToken) { disconnect(); return }
  try {
    await request('/api/logout', { method: 'POST', headers: { 'X-Beamer-UI': '1' } })
    clearSession()
    disconnect()
  } catch (error) {
    if (error.status === 401) { clearSession(); disconnect() }
    else problem.value = 'Uitloggen mislukt: ' + error.message
  }
}
function disconnect() {
  clearInterval(pollTimer)
  connected.value = false
  otaCode.value = ''
  otaError.value = ''
  stateReceived.value = false
  positionKnown.value = false
  magnetDiagnostic.value = false
  magnetCountEdited.value = false
  travelEdited.value = false
  commandGeneration++
  currentState.value = 'Onbekend'
  lastResult.value = 'Verbinding verbroken.'
}
async function showOtaCode() {
  if (!connected.value || otaLoading.value) return
  otaLoading.value = true
  otaError.value = ''
  try {
    const code = await request('/api/ota-code', { method: 'POST', headers: { 'X-Beamer-UI': '1' }, cache: 'no-store' })
    if (connected.value) otaCode.value = code.trim()
  } catch (error) {
    otaError.value = 'OTA-code ophalen mislukt: ' + error.message
  } finally {
    otaLoading.value = false
  }
}
async function send(command, label, value = null) {
  if (!connected.value || busy.value) return
  busy.value = true; problem.value = ''; commandGeneration++
  try {
    const body = new URLSearchParams({ command })
    if (value !== null) body.set('value', String(value))
    const reply = await request('/api/command', { method: 'POST', headers: { 'X-Beamer-UI': '1' }, body })
    const accepted = reply.split(/\r?\n/).some(line =>
      line.startsWith('BEAMER|1|ACK|') && fieldsFromLine(line).command === command
    )
    if (accepted && command === 'm') magnetCountEdited.value = false
    if (accepted && (command === 'd' || command === 't')) travelEdited.value = false
    handleResponse(reply)
  } catch (error) { problem.value = label + ' mislukt: ' + error.message }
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
onMounted(() => { if (sessionToken) connect() })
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
            De ESP32 bewaakt de mechaniek. De schermanimatie volgt de actuele positie via wifi.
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
      <div v-if="problem" class="notice error" role="alert">{{ problem }}</div>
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
              <Wifi :size="20" />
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
                {{ connected ? 'Wifi: ' + deviceName : 'Klaar om te verbinden' }}
              </span>
            </div>
            <span :class="['dot', { online: connected }]">
            </span>
          </div>
          <form v-if="!connected" class="login-form" @submit.prevent="connect">
            <label>Gebruikersnaam<input v-model="username" autocomplete="username" maxlength="32" :required="!sessionToken" /></label>
            <label>Wachtwoord<input v-model="password" type="password" autocomplete="current-password" maxlength="64" :required="!sessionToken" /></label>
            <label class="remember-option"><input v-model="remember" type="checkbox" /> Onthoud mij op deze browser</label>
            <Button type="submit" class="full" :disabled="connecting">
              <Wifi :size="17"/> {{ connecting ? 'Verbinden…' : 'Inloggen en verbinden' }}
            </Button>
          </form>
          <Button v-else variant="secondary" class="full" @click="logout">
            <Unplug :size="17"/> Uitloggen
          </Button>
          <p v-if="connected" class="hint">Live status via wifi beschikbaar.</p>
        </section>
        <section v-if="connected" class="card status-card">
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
          <Button variant="ghost" :disabled="busy" @click="send('q', 'Status opvragen')">
            Status vernieuwen
          </Button>
        </section>
        <section v-if="connected" class="card controls functional-card">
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
        <section v-if="connected" class="card calibration-card">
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
            Wijzig instellingen op nulpositie. De ESP32 bewaart ze in flashgeheugen.
          </p>
          <div class="calibration-step">
            <strong>
              1. Magneetpatroon
            </strong>
            <label>
              Aantal magneten per omwenteling
              <input v-model.number="magnetCount" @input="magnetCountEdited = true" type="number" min="2" max="32" :disabled="busy || !atZero"/>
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
              Vanaf de fysieke nulpositie meet de ESP32 {{ magnetCount || 5 }} nieuwe magneetpulsen, de afstand en de signaalbreedte. Daarna zoekt hij opnieuw nul.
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
                <input v-model="travelMode" @change="travelEdited = true" type="radio" value="degrees">
                Totale aantal graden
              </label>
              <label>
                <input v-model="travelMode" @change="travelEdited = true" type="radio" value="pulses">
                Aantal getelde magneten
              </label>
            </fieldset>
            <template v-if="travelMode === 'degrees'">
              <label>
                Uitrolhoek in graden
                <input v-model.number="travelDegrees" @input="travelEdited = true" type="number" min="1" max="3600" :disabled="busy || !atZero"/>
              </label>
              <Button variant="secondary" :disabled="busy || !atZero" @click="saveTravelDegrees">
                <Save :size="16"/>
                Graden opslaan
              </Button>
            </template>
            <template v-else>
              <label>
                Aantal Hall-pulsen
                <input v-model.number="travelPulses" @input="travelEdited = true" type="number" min="1" max="320" :disabled="busy || !atZero"/>
              </label>
              <Button variant="secondary" :disabled="busy || !atZero" @click="saveTravelPulses">
                <Save :size="16"/>
                Pulsen opslaan
              </Button>
            </template>
            <p v-if="travelEdited" class="hint">Je keuze is nog niet opgeslagen.</p>
            <p v-if="travelMode === 'degrees'">
              Bij {{ magnetCount || 5 }} magneten geeft {{ travelDegrees || 360 }}° een doel van {{ Math.max(1, Math.round((magnetCount || 5) * (travelDegrees || 360) / 360)) }} Hall-pulsen.
            </p>
            <p v-else>
              Een doel van {{ travelPulses || 1 }} pulsen met {{ magnetCount || 5 }} magneten per omwenteling is {{ ((travelPulses || 1) / (magnetCount || 5)).toFixed(1) }} omwentelingen.
            </p>
          </div>
          <p v-if="!atZero" class="calibration-warning">
            Zoek eerst de nulpositie om instellingen te wijzigen. Magneetkalibratie kan direct starten; de ESP32 zoekt dan zelf nul.
          </p>
        </section>
      </div>
      <section v-if="connected" class="debug-section">
        <details>
          <summary><MonitorUp :size="16"/> Firmware bijwerken via wifi</summary>
          <div class="debug-content">
            <p>Gebruik deze code bij het uploaden via de netwerkpoort in Arduino IDE. De code is beschikbaar na wifi-installatie en zodra de motor stilstaat.</p>
            <p>Je moet ingelogd zijn om deze code op te halen. Gebruik een vertrouwd netwerk: de verbinding is niet versleuteld.</p>
            <Button v-if="!otaCode" variant="secondary" :disabled="otaLoading" @click="showOtaCode">{{ otaLoading ? 'Ophalen…' : 'Toon OTA-code' }}</Button>
            <template v-else>
              <p><strong>OTA-code:</strong> <code>{{ otaCode }}</code></p>
              <Button variant="ghost" @click="otaCode = ''">Code verbergen</Button>
            </template>
            <p v-if="otaError" class="hint" role="alert">{{ otaError }}</p>
          </div>
        </details>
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
              <Button variant="secondary" :disabled="busy" @click="send(magnetDiagnostic ? 'z' : 'a', 'Magneetdiagnostiek')">
                Magneetdiagnostiek {{ magnetDiagnostic ? 'uitzetten' : 'aanzetten' }}
              </Button>
              <Button variant="secondary" :disabled="busy || !magnetDiagnostic || limitState === 'INVALID'" @click="send('+', 'Langzaam uitrollen')">+ Uitrollen</Button>
              <Button variant="secondary" :disabled="busy || !magnetDiagnostic || limitState !== 'RELEASED'" @click="send('-', 'Langzaam oprollen')">− Oprollen</Button>
            </div>
            <p v-if="magnetDiagnostic" class="hint">Per klik een korte beweging van maximaal 250 ms. De blauwe led brandt zolang de Hall-sensor een magneet ziet. Na uitschakelen is opnieuw nulzoeken nodig.</p>
            <p v-if="magnetDiagnostic" class="hint">Hall: {{ hallActive ? 'magneet gedetecteerd' : 'geen magneet' }} · Eindschakelaar: {{ limitState === 'PRESSED' ? 'ingedrukt' : limitState === 'RELEASED' ? 'vrij' : 'ongeldig' }}</p>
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
