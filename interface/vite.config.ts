import { defineConfig } from "vite";

// La page est construite dans dist/client ; le serveur (dist/serveur) la sert.
// En développement (npm run dev), les appels /api vont au serveur lancé par ./cain interface.
export default defineConfig({
  root: "client",
  build: {
    outDir: "../dist/client", emptyOutDir: true,
    rollupOptions: { input: { index: "client/index.html", stats: "client/stats.html" } },   // la discussion et la page de stats
  },
  server: { proxy: { "/api": "http://127.0.0.1:4747" } },
});
