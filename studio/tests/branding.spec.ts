import { expect, test } from "@playwright/test";
import { readFileSync } from "node:fs";

function pngSize(bytes: Buffer): [number, number] {
  expect(bytes.subarray(0, 8).toString("hex")).toBe("89504e470d0a1a0a");
  expect(bytes.subarray(12, 16).toString("ascii")).toBe("IHDR");
  return [bytes.readUInt32BE(16), bytes.readUInt32BE(20)];
}

test("brand sizes and configured native icon assets exist", () => {
  for (const size of [32, 40, 48, 64]) {
    const bytes = readFileSync(new URL(`../public/brand-${size}.png`, import.meta.url));
    expect(pngSize(bytes)).toEqual([size, size]);
  }
  const config = JSON.parse(readFileSync(new URL("../src-tauri/tauri.conf.json", import.meta.url), "utf8"));
  expect(config.productName).toBe("Goof Troop Boop");
  expect(config.app.windows[0].title).toBe("Goof Troop Boop");
  expect(config.bundle.icon).toContain("icons/icon.ico");
  for (const asset of config.bundle.icon as string[]) {
    const bytes = readFileSync(new URL(`../src-tauri/${asset}`, import.meta.url));
    expect(bytes.length).toBeGreaterThan(32);
    if (asset.endsWith(".png")) expect(pngSize(bytes)[0]).toBeGreaterThan(0);
    if (asset.endsWith(".ico")) expect(bytes.subarray(0, 4).toString("hex")).toBe("00000100");
    if (asset.endsWith(".icns")) expect(bytes.subarray(0, 4).toString("ascii")).toBe("icns");
  }
});

for (const [scale, size] of [[1, 32], [1.25, 40], [1.5, 48], [2, 64]]) {
  test.describe(`brand at ${scale}x`, () => {
    test.use({ deviceScaleFactor: scale });
    test("loads the matching shipped image and favicon assets", async ({ page }) => {
      await page.goto("/");
      const mark = page.locator(".brand-mark");
      await expect(mark).toBeVisible();
      await expect.poll(() => mark.evaluate((img: HTMLImageElement) => img.complete)).toBe(true);
      const image = await mark.evaluate((img: HTMLImageElement) => ({
        width: img.naturalWidth, height: img.naturalHeight, url: new URL(img.currentSrc).pathname,
      }));
      expect(image).toEqual({ width: 32, height: 32, url: `/brand-${size}.png` });
      const selected = await page.request.get(image.url);
      expect(selected.ok()).toBe(true);
      expect(pngSize(await selected.body())).toEqual([size, size]);
      await expect(page.locator(".brand-name")).toHaveText("Goof Troop Boop");
      const icons = await page.locator('link[rel="icon"]').evaluateAll((items) =>
        items.map((item) => ({ path: new URL((item as HTMLLinkElement).href).pathname,
          sizes: (item as HTMLLinkElement).sizes.value })));
      expect(icons).toEqual([{ path: "/brand-32.png", sizes: "32x32" },
        { path: "/brand-64.png", sizes: "64x64" }]);
      for (const icon of icons) {
        const response = await page.request.get(icon.path);
        expect(response.ok()).toBe(true);
        const expected = Number(icon.sizes.split("x")[0]);
        expect(pngSize(await response.body())).toEqual([expected, expected]);
      }
    });
  });
}
