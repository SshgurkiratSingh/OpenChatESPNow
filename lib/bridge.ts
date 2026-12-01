import { isState, type Command, type State } from "./model";

const SERVICE = "a97ac800-2776-4c82-b812-405ab8b54b00";
const WRITE = "a97ac801-2776-4c82-b812-405ab8b54b00";
const NOTIFY = "a97ac802-2776-4c82-b812-405ab8b54b00";
type Response = { id: number; ok: boolean; error?: string; state?: State; unchanged?: boolean };

export class Bridge {
  private device: BluetoothDevice | null = null;
  private writer: BluetoothRemoteGATTCharacteristic | null = null;
  private notifier: BluetoothRemoteGATTCharacteristic | null = null;
  private pending: { id: number; finish: (error?: Error, response?: Response) => void } | null = null;
  private id = 0;
  private sequence = 0;
  private length = 0;
  private buffer = new Uint8Array(16384);
  private receiving = false;
  private queued = 0;
  private generation = 0;
  private tail: Promise<unknown> = Promise.resolve();

  get connected() { return !!this.device?.gatt?.connected && !!this.writer; }
  get busy() { return this.queued !== 0; }

  constructor(private onDisconnect: () => void) {}

  async connect() {
    if (!globalThis.isSecureContext) throw new Error("Bluetooth requires HTTPS or localhost.");
    if (!navigator.bluetooth) throw new Error("Web Bluetooth is unavailable. Try Chrome on Android or a supported desktop browser.");
    this.device = await navigator.bluetooth.requestDevice({ filters: [{ services: [SERVICE] }] });
    this.device.addEventListener("gattserverdisconnected", this.lost);
    try {
      const server = await this.device.gatt?.connect();
      if (!server) throw new Error("The selected device has no BLE GATT server.");
      const service = await server.getPrimaryService(SERVICE);
      this.writer = await service.getCharacteristic(WRITE);
      this.notifier = await service.getCharacteristic(NOTIFY);
      this.notifier.addEventListener("characteristicvaluechanged", this.incoming);
      await this.notifier.startNotifications();
      const response = await this.request({ op: "state.get" });
      if (!response.state) throw new Error("The handheld did not return its state.");
      return response.state;
    } catch (error) {
      this.disconnect();
      throw error;
    }
  }

  disconnect() {
    this.generation++;
    this.notifier?.removeEventListener("characteristicvaluechanged", this.incoming);
    this.device?.removeEventListener("gattserverdisconnected", this.lost);
    this.device?.gatt?.disconnect();
    this.device = this.writer = this.notifier = null;
    this.receiving = false;
    this.pending?.finish(new Error("Bluetooth disconnected."));
  }

  private lost = () => {
    this.disconnect();
    this.onDisconnect();
  };

  request(command: Command): Promise<Response> {
    const generation = this.generation;
    this.queued++;
    const result = this.tail.then(() => {
      if (this.generation !== generation) throw new Error("Bluetooth disconnected.");
      return this.exchange(command);
    }).finally(() => { this.queued--; });
    this.tail = result.catch(() => undefined);
    return result;
  }

  private async exchange(command: Command): Promise<Response> {
    const writer = this.writer;
    if (!this.connected || !writer) throw new Error("Connect to the handheld first.");
    const id = ++this.id;
    const data = new TextEncoder().encode(JSON.stringify({ id, ...command }));
    if (data.length > 4096) throw new Error("The Bluetooth request is too large.");
    try {
      let write = Promise.resolve();
      const response = new Promise<Response>((resolve, reject) => {
        const timer = window.setTimeout(() => this.pending?.finish(new Error("The handheld took too long to respond.")), 25000);
        const finish = (error?: Error, response?: Response) => {
          clearTimeout(timer);
          this.pending = null;
          if (error) reject(error);
          else resolve(response!);
        };
        this.pending = { id, finish };
        write = (async () => {
          try {
            for (let offset = 0; offset < data.length && this.pending?.id === id; offset += 16) {
              const payload = data.subarray(offset, offset + 16);
              const packet = new Uint8Array(4 + payload.length);
              packet.set([0x4f, 1, (offset === 0 ? 1 : 0) | (offset + payload.length === data.length ? 2 : 0), (offset / 16) & 255]);
              packet.set(payload, 4);
              await writer.writeValueWithResponse(packet);
            }
          } catch (error) {
            if (this.pending?.id === id) finish(error instanceof Error ? error : new Error(String(error)));
          }
        })();
      });
      const result = await response;
      await write;
      return result;
    } finally {
      this.receiving = false;
    }
  }

  private incoming = (event: Event) => {
    const frame = (event.target as BluetoothRemoteGATTCharacteristic).value;
    if (!frame || !this.pending || frame.byteLength < 5 || frame.byteLength > 20) return;
    const flags = frame.getUint8(2);
    if (frame.getUint8(0) !== 0x4f || frame.getUint8(1) !== 1 || flags & ~3) return;
    const sequence = frame.getUint8(3);
    if (flags & 1) {
      this.receiving = sequence === 0;
      this.sequence = 0;
      this.length = 0;
    }
    const bytes = new Uint8Array(frame.buffer, frame.byteOffset + 4, frame.byteLength - 4);
    if (!this.receiving || sequence !== this.sequence || this.length + bytes.length > this.buffer.length) {
      this.receiving = false;
      return;
    }
    this.sequence = (this.sequence + 1) & 255;
    this.buffer.set(bytes, this.length);
    this.length += bytes.length;
    if (!(flags & 2)) return;
    this.receiving = false;
    try {
      const response = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(this.buffer.subarray(0, this.length))) as Response;
      if (response?.id !== this.pending.id) return;
      if (!response.ok) this.pending.finish(new Error(response.error || "The handheld rejected the command."));
      else if (response.state && !isState(response.state)) this.pending.finish(new Error("Unsupported handheld firmware response."));
      else this.pending.finish(undefined, response);
    } catch {
      this.pending.finish(new Error("Invalid Bluetooth response."));
    }
  };
}
