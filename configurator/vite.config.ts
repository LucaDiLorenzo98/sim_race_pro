import { defineConfig } from 'vitest/config';
import { viteSingleFile } from 'vite-plugin-singlefile';

// The build is one self-contained index.html: the Windows host embeds it as a
// resource, so the released program is a single .exe with no files beside it.
export default defineConfig({
  oxc: { jsx: { runtime: 'automatic', importSource: 'preact' } },
  plugins: [viteSingleFile()],
  build: { target: 'es2022', chunkSizeWarningLimit: 4000 },
  // During `npm run dev`, talk to a host started with `SimRacePro2.exe --no-browser`.
  server: {
    proxy: Object.fromEntries(['/api', '/ws'].map((path) => [path, {
      target: 'http://127.0.0.1:47820', ws: path === '/ws', changeOrigin: true, headers: { origin: 'http://127.0.0.1:47820' },
    }])),
  },
  test: { include: ['test/**/*.test.ts'] },
});
