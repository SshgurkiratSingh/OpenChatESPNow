import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import ts from "typescript";

const read = (name) => readFileSync(new URL(name, import.meta.url), "utf8");
const compile = (name) => ts.transpileModule(read(name), {
  compilerOptions: { target: ts.ScriptTarget.ES2022, module: ts.ModuleKind.ES2022 },
}).outputText;
const moduleUrl = (source) => "data:text/javascript;base64," + Buffer.from(source).toString("base64");
const modelUrl = moduleUrl(compile("../lib/model.ts"));
const { isState, supportsSetting } = await import(modelUrl);
const { Bridge } = await import(moduleUrl(compile("../lib/bridge.ts").replace('"./model"', JSON.stringify(modelUrl))));
const schema = JSON.parse(read("../shared/settings.json"));

const state = {
  version: 1, revision: 7, name: "Test handheld", mac: "02:00:00:00:00:01", keyReady: true,
  settings: Object.fromEntries(schema.map(({ key, default: value }) => [key, value])),
  radios: { esp: true, nrf: false }, pairSeconds: 0, contacts: [], nearby: [], messages: [],
};
const hardware = { oled: "SH1107", width: 128, height: 128, buzzerPreview: true };

test("every control variant has at least 50 distinct, valid settings", () => {
  assert.equal(new Set(schema.map((item) => item.key)).size, schema.length);
  for (const item of schema) {
    const min = item.min ?? 0;
    const max = item.max ?? (item.choices?.length ?? 2) - 1;
    assert.ok(Number.isInteger(item.default) && item.default >= min && item.default <= max, item.key);
  }
  for (const [controls, count] of [["five-way", 51], ["rotary-i2c", 53], ["rotary-gpio", 54]]) {
    const device = { ...state, hardware: { ...hardware, controls } };
    assert.ok(isState(device));
    assert.equal(schema.filter(({ key, applies }) => supportsSetting(device, key, applies)).length, count);
  }
  assert.ok(isState(state));
  assert.equal(supportsSetting({ ...state, settings: { keyTone: 1 } }, "buzzerType"), false);
});

test("BLE queues buzzer and settings commands and can read a history across sequence wrap", async () => {
  const extended = {
    ...state, hardware: { ...hardware, controls: "rotary-i2c" },
    messages: Array.from({ length: 24 }, (_, id) => ({
      id: String(id), body: "\u00e9".repeat(65), peer: state.mac, outgoing: false, broadcast: false, unread: true, status: "received",
    })),
  };
  const writerLog = [];
  const notify = new EventTarget();
  notify.startNotifications = async () => {};
  let chunks = [];
  const writer = {
    async writeValueWithResponse(packet) {
      assert.deepEqual([...packet.slice(0, 2)], [79, 1]);
      assert.ok(packet.length <= 20);
      if (packet[2] & 1) chunks = [];
      assert.equal(packet[3], chunks.length & 255);
      chunks.push(packet.slice(4));
      if (!(packet[2] & 2)) return;
      const input = JSON.parse(Buffer.concat(chunks).toString("utf8"));
      writerLog.push(input.op);
      if (input.op === "pair.start") return; // Leave a command outstanding for disconnect.
      const bytes = Buffer.from(JSON.stringify({ id: input.id, ok: true, state: input.op === "state.get" ? extended : undefined }));
      for (let offset = 0; offset < bytes.length; offset += 16) {
        const frame = Uint8Array.from([79, 1, Number(!offset) | (offset + 16 >= bytes.length ? 2 : 0),
          (offset / 16) & 255, ...bytes.subarray(offset, offset + 16)]);
        notify.value = new DataView(frame.buffer);
        notify.dispatchEvent(new Event("characteristicvaluechanged"));
      }
    },
  };
  const device = new EventTarget();
  device.gatt = {
    connected: false,
    async connect() { this.connected = true; return this; },
    disconnect() { this.connected = false; },
    async getPrimaryService() {
      return { async getCharacteristic(uuid) { return uuid.startsWith("a97ac801") ? writer : notify; } };
    },
  };
  Object.defineProperty(globalThis, "navigator", { value: { bluetooth: { async requestDevice() { return device; } } }, configurable: true });
  Object.defineProperty(globalThis, "isSecureContext", { value: true, configurable: true });
  globalThis.window = globalThis;
  let lost = false;
  const bridge = new Bridge(() => { lost = true; });
  assert.deepEqual(await bridge.connect(), extended);
  await Promise.all([bridge.request({ op: "settings.patch", values: { buzzerType: 1 } }), bridge.request({ op: "buzzer.test" })]);
  assert.deepEqual(writerLog, ["state.get", "settings.patch", "buzzer.test"]);
  const pending = bridge.request({ op: "pair.start" });
  const queued = bridge.request({ op: "pair.stop" });
  const outcomes = Promise.all([assert.rejects(pending, /disconnected/), assert.rejects(queued, /disconnected/)]);
  await new Promise((resolve) => setImmediate(resolve));
  device.dispatchEvent(new Event("gattserverdisconnected"));
  await outcomes;
  assert.ok(lost);
});
