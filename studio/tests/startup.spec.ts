import { expect, test } from "@playwright/test";
import { readFileSync } from "node:fs";
import ts from "typescript";

const source = readFileSync(new URL("../src/main.ts", import.meta.url), "utf8");
const start = source.indexOf("async function loadDefaultSong()");
const end = source.indexOf("\nfunction render()", start);
if (start < 0 || end <= start) throw new Error("Startup function missing");
const compiled = ts.transpileModule(source.slice(start, end), {
  compilerOptions: { target: ts.ScriptTarget.ES2022 },
}).outputText;

function harness(error?: string, fonts = true, readOnly = false, extract = false) {
  return new Function("error", "fonts", "readOnly", "extract", `
    let state, songSource, activeTrack, renders = 0, wired = 0, message = "", asked = 0;
    const title = {textContent: ""};
    const $ = () => title;
    const status = value => {message = value;};
    const document = {fonts:{load:async () => fonts ? [{}] : []}};
    // extract: the user picks a ROM in the dialog, after which the bank exists
    const soundBankDialog = async () => { asked++; if (extract) error = undefined; return extract; };
    const engine = {readOnly, open:async () => {
      if (error) throw new Error(error);
      return {tracks:[{index:3,noteCount:1}]};
    }};
    const render = () => {renders++;};
    const wireGlobal = () => {wired++;};
    ${compiled}
    return {boot, snapshot:() => ({state,songSource,activeTrack,renders,wired,message,asked,title:title.textContent})};
  `)(error, fonts, readOnly, extract);
}

test("missing startup bank asks for the user's ROM and, if declined, points to the menu", async () => {
  const app = harness("cannot open file");
  await app.boot();
  expect(app.snapshot()).toMatchObject({title:"No sound bank yet", wired:1, renders:0, asked:1});
  expect(app.snapshot().message).toContain("Sound bank from ROM");
  expect(app.snapshot().state).toBeUndefined();
});

test("extracting the bank from a ROM at startup loads the default song", async () => {
  const app = harness("cannot open file", true, false, true);
  await app.boot();
  expect(app.snapshot()).toMatchObject({asked:1, activeTrack:3, renders:1, wired:1,
    songSource:{cmd:"open", params:{path:""}}});
  expect(app.snapshot().message).toContain("Ready");
});

test("successful startup and browser preview retain their normal states", async () => {
  for (const readOnly of [false, true]) {
    const app = harness(undefined, true, readOnly);
    await app.boot();
    expect(app.snapshot()).toMatchObject({activeTrack:3, renders:1, wired:1,
      songSource:{cmd:"open", params:{path:""}}});
    expect(app.snapshot().message).toContain(readOnly ? "Preview mode" : "Ready");
  }
});

test("invalid banks and unavailable bundled fonts are not mislabeled as missing files", async () => {
  for (const [error, fonts, expected] of [
    ["invalid SPC", true, "invalid SPC"],
    [undefined, false, "Bundled font unavailable"],
  ] as const) {
    const app = harness(error, fonts);
    await app.boot();
    expect(app.snapshot()).toMatchObject({title:`Failed to load: ${expected}`, wired:1, renders:0, asked:0});
  }
});
