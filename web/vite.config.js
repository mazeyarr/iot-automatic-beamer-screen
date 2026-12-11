import { defineConfig } from 'vite'
import vue from '@vitejs/plugin-vue'
import tailwindcss from '@tailwindcss/vite'

export default defineConfig({
  plugins: [vue(), tailwindcss()],
  server: {
    proxy: {
      '/api': { target: process.env.BEAMER_DEVICE_URL || 'http://192.168.1.100', changeOrigin: true }
    }
  }
})
