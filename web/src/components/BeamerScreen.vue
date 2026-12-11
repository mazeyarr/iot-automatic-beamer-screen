<script setup>
import { computed } from 'vue'

const props = defineProps({
  state: { type: String, default: 'Onbekend' },
  position: { type: Number, default: 0 },
  target: { type: Number, default: 0 },
  live: { type: Boolean, default: false },
  positionKnown: { type: Boolean, default: false }
})

const progress = computed(() => {
  if (props.state === 'EXTENDED') return 1
  if (props.state === 'READY' || props.state === 'UNINITIALIZED') return 0
  return Math.min(1, props.position / Math.max(1, props.target))
})
</script>

<template>
  <div class="beamer" :class="{ 'beamer-demo': !live || !positionKnown, 'beamer-error': state.startsWith('ERROR_') }" role="img" :aria-label="live && positionKnown ? `Schermpositie ${Math.round(progress * 100)} procent, ${state}` : 'Voorbeeldanimatie; positie onbekend'">
    <div class="beamer-rail"></div>
    <div class="beamer-stage">
      <div class="beamer-fabric" :style="live && positionKnown ? { transform: `scaleY(${Math.max(0.025, progress)})` } : {}">
        <div class="beamer-glow"></div><span class="beamer-star">✳</span><div class="beamer-hill"></div>
      </div>
    </div>
    <div class="beamer-weight"></div>
    <span class="beamer-caption">{{ live && positionKnown ? `${Math.round(progress * 100)}% · live` : live ? 'Live state · positie onbekend' : 'Voorbeeld · geen live data' }}</span>
  </div>
</template>
