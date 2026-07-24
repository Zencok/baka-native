/**
 * Load packaged modules. Prefer Electron ABI when available.
 */
const assert = require("node:assert/strict");
const fs = require("node:fs");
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
const modules = (process.env.NATIVE_MODULES || "qmc2,ence,taglib")
    .split(",")
    .map((name) => name.trim())
    .filter(Boolean);

const requiredExports = {
    qmc2: ["decryptEKey", "createDecoder", "decrypt", "destroyDecoder"],
    ence: ["createDecoder", "getInfo", "getHeader", "decrypt", "destroyDecoder"],
    taglib: ["readTags", "writeTags"],
};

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
}

console.log(
    `smoke: ${modules.join(", ")} ok on ${process.platform}/${process.arch} `
    + `(modules ABI ${process.versions.modules}`
    + `${process.versions.electron ? `, electron ${process.versions.electron}` : ""})`,
);
