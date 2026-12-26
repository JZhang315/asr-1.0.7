import react from "@vitejs/plugin-react";
import { defineConfig } from "vite";

// While developing, the page comes from Vite and the data from a running coordinator.
export default defineConfig({
  plugins: [react()],
  server: { proxy: { "/api": process.env.WICKFALL_MONITOR ?? "http://127.0.0.1:7080" } },
});
