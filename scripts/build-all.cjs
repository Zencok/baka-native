/**
 * Build every native/<module> with binding.gyp against the pinned Electron headers.
 * Output: dist/<platform-arch>/*.node
 */
const fs = require("node:fs");
const path = require("node:path");
const { execFileSync, execSync } = require("node:child_process");

const root = path.resolve(__dirname, "..");
const platformKey = `${process.platform}-${process.arch}`;
const outDir = path.join(root, "dist", platformKey);
const modules = (process.env.NATIVE_MODULES || "qmc2,ence,taglib,transcode,smtc")
    .split(",")
    .map((name) => name.trim())
    .filter(Boolean);

const electronVersion = process.env.ELECTRON_VERSION
    || require(path.join(root, "package.json")).devDependencies.electron.replace(/^[^\d]*/, "");

function log(message) {
    console.log(`[build-all] ${message}`);
}

function listModules() {
    return fs.readdirSync(root, { withFileTypes: true })
        .filter((entry) =>
            entry.isDirectory()
            && modules.includes(entry.name)
            && fs.existsSync(path.join(root, entry.name, "binding.gyp")))
        .map((entry) => entry.name);
}

function prepareModule(modDir) {
    const prepareScript = path.join(modDir, "prepare.cjs");
    if (!fs.existsSync(prepareScript)) {
        return;
    }
    log(`prepare ${path.basename(modDir)}`);
    execFileSync(process.execPath, [prepareScript], {
        cwd: modDir,
        stdio: "inherit",
        env: process.env,
    });
}

function rebuildModule(modDir) {
    const args = [
        "exec",
        "node-gyp",
        "--",
        "rebuild",
        `--target=${electronVersion}`,
        `--arch=${process.arch}`,
        "--dist-url=https://electronjs.org/headers",
    ];
    log(`rebuild ${path.basename(modDir)} (electron ${electronVersion}, ${process.arch})`);
    execFileSync(
        process.platform === "win32" ? "npm.cmd" : "npm",
        args,
        {
            cwd: modDir,
            stdio: "inherit",
            env: process.env,
            shell: process.platform === "win32",
        },
    );
}

function copyNode(modName) {
    const releaseDir = path.join(root, modName, "build", "Release");
    if (!fs.existsSync(releaseDir)) {
        throw new Error(`${modName}: build/Release missing`);
    }
    const nodeFiles = fs.readdirSync(releaseDir).filter((name) => name.endsWith(".node"));
    if (!nodeFiles.length) {
        throw new Error(`${modName}: no .node produced`);
    }
    fs.mkdirSync(outDir, { recursive: true });
    for (const fileName of nodeFiles) {
        const dest = path.join(outDir, fileName);
        fs.copyFileSync(path.join(releaseDir, fileName), dest);
        log(`-> ${path.relative(root, dest).replace(/\\/g, "/")}`);
    }
}

function main() {
    const found = listModules();
    const missing = modules.filter((name) => !found.includes(name));
    if (missing.length) {
        throw new Error(`Missing required modules: ${missing.join(", ")}`);
    }

    log(`platform=${platformKey} modules=${found.join(",")}`);
    fs.rmSync(outDir, { recursive: true, force: true });
    fs.mkdirSync(outDir, { recursive: true });

    for (const name of found) {
        const modDir = path.join(root, name);
        prepareModule(modDir);
        rebuildModule(modDir);
        copyNode(name);
    }

    // Lightweight load check under host node (N-API). Electron smoke is separate.
    for (const name of found) {
        const modulePath = path.join(outDir, `${name}.node`);
        // eslint-disable-next-line import/no-dynamic-require, global-require
        const binding = require(modulePath);
        if (!binding || typeof binding !== "object") {
            throw new Error(`Failed to load ${modulePath}`);
        }
    }
    log("done");
}

main();
