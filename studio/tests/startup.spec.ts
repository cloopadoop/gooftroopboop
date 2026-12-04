import { expect, test } from "@playwright/test";
import { readFileSync } from "node:fs";
import ts from "typescript";

const source = readFileSync(new URL("../src/main.ts", import.meta.url), "utf8");
const start = source.indexOf("async function boot()");
const end = source.indexOf("\nfunction render()", start);
if (start < 0 || end <= start) throw new Error("Startup function missing");
const compiled = ts.transpileModule(source.slice(start, end), {
  compilerOptions: { target: ts.ScriptTarget.ES2022 },
}).outputText;

function harness(error?: string, fonts = true, readOnly = false) {
  return new Function("error", "fonts", "readOnly", `
    let state, songSource, activeTrack, renders = 0, wired = 0, message = "";
    const title = {textContent: ""};
    const $ = () => title;
    const status = value => {message = value;};
    const document = {fonts:{load:async () => fonts ? [{}] : []}};
    const engine = {readOnly, open:async () => {
      if (error) throw new Error(error);
      return {tracks:[{index:3,noteCount:1}]};
    }};
    const render = () => {renders++;};
    const wireGlobal = () => {wired++;};
    ${compiled}
    return {boot, snapshot:() => ({state,songSource,activeTrack,renders,wired,message,title:title.textContent})};
  `)(error, fonts, readOnly);
}

test("missing startup bank explains user-supplied setup and keeps controls wired", async () => {
  const app = harness("cannot open file");
  await app.boot();
  expect(app.snapshot()).toMatchObject({title:"No soundbank loaded", wired:1, renders:0});
  expect(app.snapshot().message).toContain("GTB_SOUNDBANK");
  expect(app.snapshot().message).toContain("your own compatible soundbank.spc");
  expect(app.snapshot().state).toBeUndefined();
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
    expect(app.snapshot()).toMatchObject({title:`Failed to load: ${expected}`, wired:1, renders:0});
    expect(app.snapshot().message).not.toContain("GTB_SOUNDBANK");
  }
});
