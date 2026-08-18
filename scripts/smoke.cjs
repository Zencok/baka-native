/**
 * Load packaged modules. Prefer Electron ABI when available.
 */
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const { spawnSync } = require("node:child_process");

const root = path.resolve(__dirname, "..");
const args = process.argv.slice(2);

if (args.includes("--electron") && !process.versions.electron) {
    let electronPath;
    try {
        electronPath = require("electron");
    } catch {
        console.log("smoke: electron package not installed; host-node smoke only");
    }
    if (electronPath) {
        const result = spawnSync(
            electronPath,
            [__filename, ...args.filter((arg) => arg !== "--electron")],
            {
                cwd: root,
                env: { ...process.env, ELECTRON_RUN_AS_NODE: "1" },
                stdio: "inherit",
            },
        );
        process.exit(result.status ?? 1);
    }
}

const platformKey = process.env.NATIVE_PLATFORM_KEY || `${process.platform}-${process.arch}`;
const distDir = path.resolve(
    process.env.NATIVE_DIST_DIR || path.join(root, "dist", platformKey),
);
const modules = (process.env.NATIVE_MODULES || "qmc2,ence,taglib,transcode,smtc")
    .split(",")
    .map((name) => name.trim())
    .filter(Boolean);

const requiredExports = {
    qmc2: ["decryptEKey", "createDecoder", "decrypt", "destroyDecoder"],
    ence: ["createDecoder", "getInfo", "getHeader", "decrypt", "destroyDecoder"],
    taglib: ["readTags", "writeTags"],
    transcode: ["probeMp4AudioCodec", "probeAudioCodec", "transcode"],
    smtc: ["isSupported", "initialize", "update", "clear", "dispose"],
};

function mp4Box(type, ...payloads) {
    const payload = Buffer.concat(payloads);
    const output = Buffer.alloc(8 + payload.length);
    output.writeUInt32BE(output.length, 0);
    output.write(type, 4, 4, "ascii");
    payload.copy(output, 8);
    return output;
}

function createProbeFixture(sampleEntryType) {
    const sampleEntry = mp4Box(sampleEntryType, Buffer.alloc(28));
    const stsdHeader = Buffer.alloc(8);
    stsdHeader.writeUInt32BE(1, 4);
    return Buffer.concat([
        mp4Box("ftyp", Buffer.from("M4A "), Buffer.alloc(12)),
        mp4Box(
            "moov",
            mp4Box(
                "trak",
                mp4Box(
                    "mdia",
                    mp4Box("minf", mp4Box("stbl", mp4Box("stsd", stsdHeader, sampleEntry))),
                ),
            ),
        ),
    ]);
}

assert.ok(fs.existsSync(distDir), `dist dir missing: ${distDir}`);
for (const name of modules) {
    const modulePath = path.join(distDir, `${name}.node`);
    assert.ok(fs.existsSync(modulePath), `missing ${modulePath}`);
    // eslint-disable-next-line import/no-dynamic-require, global-require
    const binding = require(modulePath);
    assert.equal(typeof binding, "object");
    for (const exportName of requiredExports[name] || []) {
        assert.equal(typeof binding[exportName], "function", `${name}.${exportName}`);
    }
    if (name === "transcode") {
        const tempDirectory = fs.mkdtempSync(path.join(os.tmpdir(), "baka-transcode-smoke-"));
        try {
            for (const [sampleEntry, expectedCodec] of [
                ["mp4a", "aac"],
                ["fLaC", "flac"],
                ["ac-4", "ac4"],
            ]) {
                const fixturePath = path.join(tempDirectory, `${expectedCodec}.m4a`);
                fs.writeFileSync(fixturePath, createProbeFixture(sampleEntry));
                assert.equal(binding.probeMp4AudioCodec(fixturePath), expectedCodec);
            }
        } finally {
            fs.rmSync(tempDirectory, { recursive: true, force: true });
        }
    }
    if (name === "smtc") {
        assert.equal(
            binding.isSupported(),
            process.platform === "win32" || process.platform === "darwin",
        );
        if (process.platform === "darwin") {
            binding.initialize(Buffer.alloc(0), () => undefined);
            binding.update({
                mediaType: "music",
                title: "BakaMusic native smoke",
                artist: "BakaMusic",
                album: "System Media Controls",
                artwork: "",
                appMediaId: "native-smoke:darwin",
                state: "paused",
                position: 1,
                duration: 2,
                playbackRate: 1,
                volume: 0.5,
                repeatMode: "queue-repeat",
                nextEnabled: true,
                previousEnabled: true,
                updateMetadata: true,
            });
            binding.clear();
            binding.dispose();
        }
    }
}

console.log(
    `smoke: ${modules.join(", ")} ok on ${process.platform}/${process.arch} `
    + `(modules ABI ${process.versions.modules}`
    + `${process.versions.electron ? `, electron ${process.versions.electron}` : ""})`,
);
