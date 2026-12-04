import { expect, test } from "@playwright/test";
import { readFileSync } from "node:fs";
import ts from "typescript";

const source = readFileSync(new URL("../src/main.ts", import.meta.url), "utf8");
const dialog = ts.transpileModule(source.slice(source.indexOf("function compatibilityDialog():"),
  source.indexOf("function optimizeDialog():")), {
  compilerOptions: { target: ts.ScriptTarget.ES2022 },
}).outputText;

async function mount(page: any, policy: any = { mode: "stock" }, reject = false) {
  await page.goto("/");
  await page.evaluate(({ code, policy, reject }: any) => {
    const w = window as any;
    const state = { compatibility: policy };
    w.compatCalls = []; w.compatDirty = false; w.compatStops = 0; w.compatState = state;
    const engine = { readOnly: false, request: async (cmd: string, params: any) => {
      w.compatCalls.push({ cmd, params });
      if (reject) throw new Error("unsupported early-driver LFO subtype");
      return { state: { compatibility: params.compatibility } };
    } };
    const open = new Function("state", "engine", "$", "status", "setSongState", "audio",
      "invalidateRender", "markDirty", "render", `${code}; return compatibilityDialog;`)(
      state, engine, (id: string) => document.getElementById(id),
      (message: string) => { w.compatMessage = message; },
      (next: any) => Object.assign(state, next), { stop: () => { w.compatStops++; } },
      () => {}, () => { w.compatDirty = true; }, () => {});
    w.openCompatibility = open; open();
  }, { code: dialog, policy, reject });
}

test("stock mode is the default and cancelling sends no change", async ({ page }) => {
  await mount(page);
  await expect(page.locator("#compat-mode")).toHaveValue("stock");
  await expect(page.locator("#compat-early")).toBeHidden();
  await page.locator("#compat-cancel").click();
  expect(await page.evaluate(() => (window as any).compatCalls)).toEqual([]);
});

test("enabling requires an explicit source and sends the visible settings", async ({ page }) => {
  await mount(page);
  await page.locator("#compat-mode").selectOption("early-capcom-v1");
  await page.locator("#compat-apply").click();
  expect(await page.evaluate(() => (window as any).compatCalls)).toEqual([]);
  await page.locator("#compat-source").selectOption("final-fight");
  await expect(page.locator("#compat-volume")).toHaveValue("88");
  await page.locator("#compat-volume").fill("64");
  await page.locator("#compat-channel").selectOption("mono");
  await page.locator("#compat-apply").click();
  expect(await page.evaluate(() => (window as any).compatCalls)).toEqual([{
    cmd: "setCompatibility", params: { compatibility: {
      mode: "early-capcom-v1", sourceProfile: "final-fight", headerVolume: 64, channelMode: "mono",
    } },
  }]);
  await expect(page.locator("#modal-back")).not.toHaveClass(/show/);
  expect(await page.evaluate(() => (window as any).compatDirty)).toBe(true);
});

test("saved settings populate the dialog and switching back sends stock only", async ({ page }) => {
  await mount(page, { mode: "early-capcom-v1", sourceProfile: "un-squadron", headerVolume: 120, channelMode: "mono" });
  await expect(page.locator("#compat-source")).toHaveValue("un-squadron");
  await expect(page.locator("#compat-volume")).toHaveValue("120");
  await expect(page.locator("#compat-channel")).toHaveValue("mono");
  await page.locator("#compat-mode").selectOption("stock");
  await page.locator("#compat-apply").click();
  expect(await page.evaluate(() => (window as any).compatCalls[0].params)).toEqual({ compatibility: { mode: "stock" } });
});

test("engine rejection preserves policy and lets the user revise or cancel", async ({ page }) => {
  await mount(page, { mode: "stock" }, true);
  await page.locator("#compat-mode").selectOption("early-capcom-v1");
  await page.locator("#compat-source").selectOption("final-fight");
  await page.locator("#compat-apply").click();
  await expect(page.locator("#compat-error")).toContainText("LFO subtype");
  await expect(page.locator("#modal-back")).toHaveClass(/show/);
  await expect(page.locator("#compat-apply")).toBeEnabled();
  expect(await page.evaluate(() => (window as any).compatState.compatibility)).toEqual({ mode: "stock" });
  expect(await page.evaluate(() => (window as any).compatDirty)).toBe(false);
  expect(await page.evaluate(() => (window as any).compatStops)).toBe(0);
});
