import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";

// "npm run dev" serves the page with live reload and forwards the API to a running game server.
export default defineConfig({
  plugins: [react()],
  base: "./",
  build: { outDir: "dist", assetsInlineLimit: 0, chunkSizeWarningLimit: 700 },
  server: { proxy: { "/api": { target: process.env.ARENA_PORTAL ?? "https://127.0.0.1:8090", secure: false } } },
});
