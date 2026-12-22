import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';
import tailwindcss from '@tailwindcss/vite';

const disableHmrWsClient = {
  name: 'disable-hmr-ws-client',
  apply: 'serve' as const,
  transform(code: string, id: string) {
    if (id.includes('/vite/dist/client/client.mjs') || id.endsWith('/@vite/client')) {
      return code.replace(
        'transport.connect(createHMRHandler(handleMessage));',
        '/* HMR WebSocket disabled for non-HMR preview */',
      );
    }
    return null;
  },
};

export default defineConfig({
  plugins: [react(), tailwindcss(), disableHmrWsClient],
  build: {
    emptyOutDir: false,
  },
  server: {
    host: '0.0.0.0',
    port: 3000,
    allowedHosts: true,
    hmr: false,
    ws: false,
  },
});
