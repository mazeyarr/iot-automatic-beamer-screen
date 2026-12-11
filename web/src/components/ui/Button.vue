<script setup>
import { cva } from 'class-variance-authority'
import { clsx } from 'clsx'
import { twMerge } from 'tailwind-merge'
const props = defineProps({ variant: { type: String, default: 'default' }, disabled: Boolean, type: { type: String, default: 'button' }, class: { type: String, default: '' } })
const styles = cva('ui-button', { variants: { variant: { default: 'primary', secondary: 'secondary', danger: 'danger', ghost: 'ghost' } } })
</script>
<template><button :type="type" :disabled="disabled" :class="twMerge(clsx(styles({ variant }), props.class))"><slot /></button></template>
