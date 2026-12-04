import { expect, test } from "@playwright/test";
import { readFileSync } from "node:fs";
import ts from "typescript";

const source = readFileSync(new URL("../src/main.ts", import.meta.url), "utf8");
const functions = source.slice(source.indexOf("function isBudgetFailure("),
  source.indexOf("// Insert a drawn note."));
const compiled = ts.transpileModule(functions, {
  compilerOptions: { target: ts.ScriptTarget.ES2022 },
}).outputText;

function harness() {
  return new Function(`${compiled}
    let ghosts = [], dirty = false, message = "", displayed = [];
    const markDirty = () => { dirty = true; };
    const status = (text) => { message = text; };
    const roll = { setGhosts: (notes) => { displayed = [...notes]; } };
    return { reject: addNoteFailed, summary: ghostRejectionSummary,
      state: () => ({ghosts, dirty, message, displayed}) };
  `)();
}

test("rest and track placement failures stay visible without creating budget ghosts", () => {
  for (const reason of [
    "Requested length exceeds the available rest; no edit was made.",
    "no room on any track at that position (A note is still sounding)",
    "Cannot insert inside tied notes.",
  ]) {
    const app = harness();
    app.reject({ track: 0, tick: 96, pitch: 60, len: 48, reason });
    expect(app.state().ghosts).toEqual([]);
    expect(app.state().displayed).toEqual([]);
    expect(app.state().dirty).toBe(false);
    expect(app.state().message).not.toContain("byte budget");
    expect(app.state().message.length).toBeGreaterThan(0);
  }
});

test("saved placement ghosts are not falsely described as allocation failures", () => {
  const app = harness();
  const ghost = { track: 2, tick: 744, pitch: 61, len: 12,
    reason: "Requested length exceeds the available rest; no edit was made." };
  expect(app.summary([ghost])).toContain("still cannot be placed");
  expect(app.summary([ghost])).toContain("timing/settings");
  expect(app.summary([ghost])).not.toContain("byte budget");
  expect(app.summary([ghost, { ...ghost, reason: "Song requires 100 bytes but only 90 bytes are allocated." }]))
    .not.toContain("still don't fit the song's byte budget");
  expect(app.summary([{ ...ghost, reason: "Song requires 100 bytes but only 90 bytes are allocated." }]))
    .toContain("still don't fit the song's byte budget");
});

test("retry preserves rejected ghosts with the current error and updates the view", async () => {
  const retrySource = source.slice(source.indexOf("async function retryGhosts("),
    source.indexOf("async function legalize("));
  const retryCompiled = ts.transpileModule(retrySource, {
    compilerOptions: { target: ts.ScriptTarget.ES2022 },
  }).outputText;
  const make = new Function(`${retryCompiled}
    let ghosts = [
      {track:2,tick:744,pitch:61,len:12,reason:"old allocation error"},
      {track:2,tick:756,pitch:59,len:12,reason:"old allocation error"},
    ], displayed = [], dirty = false, editsSinceDiscard = 0, states = [];
    const engine = {request: async (command, params) => {
      if (params.tick === 744) throw new Error("Requested length exceeds the available rest; no edit was made.");
      return {state:{accepted:true}};
    }};
    const markDirty = () => { dirty = true; };
    const setSongState = (state) => { states.push(state); };
    const roll = {setGhosts: (notes) => { displayed = [...notes]; }};
    return {retry:retryGhosts,state:()=>({ghosts,displayed,dirty,editsSinceDiscard,states})};
  `);
  const app = make();
  expect(await app.retry()).toBe(1);
  expect(app.state().ghosts).toEqual([{
    track:2,tick:744,pitch:61,len:12,
    reason:"Requested length exceeds the available rest; no edit was made.",
  }]);
  expect(app.state().displayed).toEqual(app.state().ghosts);
  expect(app.state().dirty).toBe(true);
  expect(app.state().editsSinceDiscard).toBe(1);
  expect(app.state().states).toEqual([{accepted:true}]);
});

test("actual allocation failures retain a recoverable ghost", () => {
  for (const reason of [
    "Song requires 100 bytes but only 90 bytes are allocated.",
    "sequence (100 bytes) exceeds the ARAM song window (90 bytes)",
  ]) {
    const app = harness();
    const ghost = { track: 0, tick: 96, pitch: 60, len: 48, reason };
    app.reject(ghost);
    expect(app.state().ghosts).toEqual([ghost]);
    expect(app.state().displayed).toEqual([ghost]);
    expect(app.state().dirty).toBe(true);
    expect(app.state().message).toContain("byte budget");
  }
});
