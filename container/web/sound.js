/* The PC speaker of OctoOS. QEMU sends what it plays through a VNC connection,
 * like the picture, but noVNC doesn't know about that. So this is a second
 * connection, which never asks for a picture. */

const RATE = 32000;             /* that of QEMU, so it needn't convert it */

/* All that QEMU wants to know, at once. */
const HELLO = new Uint8Array([
    ...new TextEncoder().encode("RFB 003.008\n"),
    1,                                  /* without a password */
    1,                                  /* others may be connected, too */
    2, 0, 0, 1, 255, 255, 254, 253,     /* encoding -259: sound */
    255, 1, 0, 2, 0, 1, 0, 0, RATE >> 8, RATE & 255,    /* bytes, mono */
    255, 1, 0, 0                        /* go on */
]);

let context, speaker;
let spare = 0;                  /* seconds: a piece may be late by that much */
let end = 0;                    /* until then there is something to play */
let first;                      /* the next piece is the first of a tone */

/* Browsers let a page be heard once somebody has clicked there or typed. */
function wake() {
    context.resume();
    end = Math.max(end, context.currentTime);
}

/* A sound card in use keeps many a laptop awake. So it rests after a minute
 * without tones, keys and clicks. */
function rest() {
    if (context.currentTime > end + 60)
        context.suspend();
}

/* A piece of a tone: bytes, with silence at 128. */
function play(data) {
    const now = context.currentTime, ahead = end - now;
    /* Seconds that the sound card gets at once. Some browsers don't say it. */
    const block = context.baseLatency || 0.01;
    if (ahead > spare + block + 0.04)
        return;                 /* it was held up: better lose that than lag */

    let n = data.length;
    if (first || ahead <= 0) {
        /* If pieces come too late, more should be in hand; but not for ever. */
        spare = first ? Math.max(spare - 0.0005, block + 0.02)
                      : Math.min(spare + 0.01, block + 0.09);
        end = Math.max(end + 0.01, now + spare);
    } else if (ahead < spare - 0.01) {
        /* The clocks of QEMU and of the sound card are never quite the same,
         * but nobody hears if a piece is longer or shorter by one sample. */
        n++;
    } else if (ahead > spare + 0.02 && n > 1) {
        n--;
    }
    first = false;

    const buffer = context.createBuffer(1, n, RATE);
    buffer.copyToChannel(Float32Array.from({ length: n }, (_, i) =>
        (data[Math.min(i, data.length - 1)] - 128) / 128), 0);
    const source = new AudioBufferSourceNode(context, { buffer });
    source.connect(speaker);
    source.start(end);
    end += n / RATE;
}

function connect() {
    const socket = new WebSocket(`ws://${location.host}/screen`);
    let data = new Uint8Array(), more;

    async function read(n) {
        while (data.length < n)
            await new Promise(resolve => more = resolve);
        const bytes = data.slice(0, n);
        data = data.subarray(n);
        return bytes;
    }
    const number = async () =>
        new DataView((await read(4)).buffer).getUint32(0);

    async function listen() {
        await read(12);                         /* the version */
        await read((await read(1))[0]);         /* the kinds of passwords */
        await read(4 + 4 + 16);                 /* it's right; the picture */
        await read(await number());             /* its name */
        for (;;) {
            const [kind, , , what] = await read(4);
            if (kind == 0)
                await read(12);                 /* yes, there will be sound */
            if (what == 2) {
                play(await read(await number()));
            } else {
                first = true;                   /* a tone begins, or ends */
                wake();
            }
        }
    }

    socket.binaryType = "arraybuffer";
    socket.onopen = () => socket.send(HELLO);
    socket.onmessage = event => {
        const old = data, added = new Uint8Array(event.data);
        data = new Uint8Array(old.length + added.length);
        data.set(old);
        data.set(added, old.length);
        more?.();
    };
    socket.onclose = () => setTimeout(connect, 2000);
    listen().finally(() => socket.close());     /* only after a mistake */
}

function begin() {
    if (!context) {
        context = new AudioContext({ sampleRate: RATE });
        setInterval(rest, 10000);
        /* A small speaker has no deep and no very high tones, and a square
         * wave is loud. */
        speaker = new BiquadFilterNode(context, {
            type: "bandpass", frequency: 1000, Q: 0.4
        });
        speaker.connect(new GainNode(context, { gain: 0.1 }))
            .connect(context.destination);
        connect();
    }
    wake();
}

for (const event of ["keydown", "mousedown", "touchend"])
    addEventListener(event, begin, true);
