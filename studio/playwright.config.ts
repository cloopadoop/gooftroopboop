import { defineConfig, devices } from "@playwright/test";
const port = Number(process.env.GTB_TEST_PORT || 4173);
if (!Number.isInteger(port) || port < 1024 || port > 65535) throw new Error("Invalid GTB_TEST_PORT");

export default defineConfig({
  testDir: "./tests",
  outputDir: "output/playwright/results",
  fullyParallel: true,
  // Keep local runs bounded while the native toolchain or other apps are open.
  // Large CPU counts otherwise launch enough browsers to exhaust Windows commit.
  workers: 2,
  forbidOnly: Boolean(process.env.CI),
  retries: process.env.CI ? 2 : 0,
  timeout: 90_000,
  reporter: [
    ["line"],
    ["html", { outputFolder: "output/playwright/report", open: "never" }],
  ],
  use: {
    channel: process.env.GTB_TEST_BROWSER_CHANNEL,
    navigationTimeout: 90_000,
    baseURL: `http://127.0.0.1:${port}`,
    screenshot: "only-on-failure",
    trace: "retain-on-failure",
  },
  webServer: {
    command: `"${process.execPath}" node_modules/vite/bin/vite.js --host 127.0.0.1 --port ${port} --strictPort`,
    url: `http://127.0.0.1:${port}`,
    reuseExistingServer: false,
  },
  projects: [
    {
      name: "chromium",
      use: { ...devices["Desktop Chrome"] },
    },
  ],
});
