import { expect, test } from "@playwright/test";
import { readFileSync } from "node:fs";

test("font declarations cannot return to installed font families", () => {
  const css = readFileSync(new URL("../src/style.css", import.meta.url), "utf8");
  const canvas = readFileSync(new URL("../src/pianoroll.ts", import.meta.url), "utf8");
  expect(css).not.toMatch(/local\s*\(/i);
  for (const declaration of css.matchAll(/(?:font-family|--font)\s*:\s*([^;]+);/g)) {
    expect(declaration[1].trim()).toMatch(/^(?:"GTB Mono"(?:, monospace)?|var\(--font\)|inherit)$/);
  }
  for (const declaration of canvas.matchAll(/ctx\.font\s*=\s*"([^"]+)"/g)) {
    expect(declaration[1]).toMatch(/^\d+px 'GTB Mono', monospace$/);
  }
});

test("UI and canvas use the shipped font before the song is displayed", async ({ page }) => {
  await page.addInitScript(() => {
    const seen: string[] = [];
    (window as any).canvasFonts = seen;
    const original = CanvasRenderingContext2D.prototype.fillText;
    CanvasRenderingContext2D.prototype.fillText = function (...args: Parameters<typeof original>) {
      seen.push(this.font);
      return original.apply(this, args);
    };
  });
  const font = page.waitForResponse(r => r.url().endsWith("/fonts/RobotoMono-VariableFont_wght.ttf"));
  await page.goto("/");
  expect((await font).ok()).toBeTruthy();
  await expect(page.locator("#song-title")).toContainText("Hamlet");
  expect(await page.evaluate(() => document.fonts.check('13px "GTB Mono"'))).toBeTruthy();
  const families = await page.locator("body, button, input, select, textarea").evaluateAll(
    elements => elements.map(el => getComputedStyle(el).fontFamily));
  expect(families.every(family => family.includes("GTB Mono"))).toBeTruthy();
  for (const width of [1280, 900]) {
    await page.setViewportSize({ width, height: 800 });
    const clipped = await page.locator('.chan .name').evaluateAll(elements =>
      elements.filter(el => el.scrollWidth > el.clientWidth).map(el => el.textContent));
    expect(clipped).toEqual([]);
  }
  await expect.poll(() => page.evaluate(() => (window as any).canvasFonts.length)).toBeGreaterThan(0);
  expect(await page.evaluate(() => (window as any).canvasFonts.every((font: string) => font.includes("GTB Mono")))).toBeTruthy();
});
