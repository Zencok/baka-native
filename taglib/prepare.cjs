/**
 * Fetch TagLib v2.3.1 and build a static library into deps/.
 * Invoked by the main repo scripts/build-native.js before node-gyp rebuild.
 */
const fs = require("node:fs");
const path = require("node:path");
const https = require("node:https");
const http = require("node:http");
const { execFileSync, execSync, spawnSync } = require("node:child_process");
const { createHash } = require("node:crypto");

const TAGLIB_VERSION = "2.3.1";
const TAGLIB_TARBALL = `taglib-${TAGLIB_VERSION}.tar.gz`;
const TAGLIB_URL =
    process.env.TAGLIB_SOURCE_URL
    || `https://github.com/taglib/taglib/releases/download/v${TAGLIB_VERSION}/${TAGLIB_TARBALL}`;
// Optional integrity pin (release asset may rotate hosts; override via env).
const TAGLIB_SHA256 = process.env.TAGLIB_SHA256 || "";

const moduleRoot = __dirname;
const thirdPartyDir = path.join(moduleRoot, "third_party");
const sourceDir = path.join(thirdPartyDir, `taglib-${TAGLIB_VERSION}`);
const tarballPath = path.join(thirdPartyDir, TAGLIB_TARBALL);
const depsDir = path.join(moduleRoot, "deps");
const buildDir = path.join(moduleRoot, "deps-build");
const stampPath = path.join(depsDir, ".taglib-build-stamp");
const stampValue = `taglib-${TAGLIB_VERSION}-static-nozlib-mt-rtti`;

function log(message) {
    console.log(`[prepare-taglib] ${message}`);
}

function findCmake() {
    if (process.env.CMAKE && fs.existsSync(process.env.CMAKE)) {
        return process.env.CMAKE;
    }
    const which = spawnSync(
        process.platform === "win32" ? "where" : "which",
        ["cmake"],
        { encoding: "utf8" },
    );
    if (which.status === 0) {
        const first = which.stdout.split(/\r?\n/).map((line) => line.trim()).find(Boolean);
        if (first && fs.existsSync(first)) {
            return first;
        }
    }
    if (process.platform === "win32") {
        const vswhere = path.join(
            process.env["ProgramFiles(x86)"] || "C:\\Program Files (x86)",
            "Microsoft Visual Studio",
            "Installer",
            "vswhere.exe",
        );
        if (fs.existsSync(vswhere)) {
            const installPath = execFileSync(vswhere, [
                "-latest",
                "-products",
                "*",
                "-requires",
                "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                "-property",
                "installationPath",
            ], { encoding: "utf8" }).trim();
            const candidates = [
                path.join(
                    installPath,
                    "Common7",
                    "IDE",
                    "CommonExtensions",
                    "Microsoft",
                    "CMake",
                    "CMake",
                    "bin",
                    "cmake.exe",
                ),
                path.join(installPath, "Common7", "IDE", "CommonExtensions", "Microsoft", "CMake", "bin", "cmake.exe"),
            ];
            for (const candidate of candidates) {
                if (fs.existsSync(candidate)) {
                    return candidate;
                }
            }
        }
        for (const candidate of [
            "C:\\Program Files\\CMake\\bin\\cmake.exe",
            "C:\\Program Files (x86)\\CMake\\bin\\cmake.exe",
        ]) {
            if (fs.existsSync(candidate)) {
                return candidate;
            }
        }
    }
    throw new Error("cmake not found; install CMake or set CMAKE=/path/to/cmake");
}

function downloadOnce(url, dest) {
    return new Promise((resolve, reject) => {
        const file = fs.createWriteStream(dest);
        const get = url.startsWith("https:") ? https.get : http.get;
        const request = get(url, {
            headers: { "User-Agent": "BakaMusic-prepare-taglib" },
            timeout: 120_000,
        }, (response) => {
            if (
                response.statusCode >= 300
                && response.statusCode < 400
                && response.headers.location
            ) {
                file.close();
                fs.rmSync(dest, { force: true });
                downloadOnce(response.headers.location, dest).then(resolve, reject);
                return;
            }
            if (response.statusCode !== 200) {
                file.close();
                fs.rmSync(dest, { force: true });
                reject(new Error(`download failed: HTTP ${response.statusCode} for ${url}`));
                return;
            }
            response.pipe(file);
            file.on("finish", () => file.close(() => resolve()));
        });
        request.on("timeout", () => {
            request.destroy(new Error(`download timeout for ${url}`));
        });
        request.on("error", (error) => {
            file.close();
            fs.rmSync(dest, { force: true });
            reject(error);
        });
    });
}

async function download(url, dest) {
    const attempts = 4;
    let lastError;
    for (let i = 1; i <= attempts; i += 1) {
        try {
            await downloadOnce(url, dest);
            return;
        } catch (error) {
            lastError = error;
            log(`download attempt ${i}/${attempts} failed: ${error.message || error}`);
            fs.rmSync(dest, { force: true });
            if (i < attempts) {
                await new Promise((resolve) => setTimeout(resolve, i * 1500));
            }
        }
    }
    throw lastError;
}

function sha256File(filePath) {
    const hash = createHash("sha256");
    hash.update(fs.readFileSync(filePath));
    return hash.digest("hex");
}

function extractTarball(archive, destParent) {
    fs.mkdirSync(destParent, { recursive: true });
    // Windows 10+ and CI runners ship tar; use it for .tar.gz.
    execFileSync("tar", ["-xzf", archive, "-C", destParent], { stdio: "inherit" });
}

function libraryExists() {
    const libDir = path.join(depsDir, "lib");
    if (!fs.existsSync(libDir)) {
        return false;
    }
    return fs.readdirSync(libDir).some((name) =>
        /^tag(\.lib|\.a)$/i.test(name) || /^libtag(\.a|\.lib)$/i.test(name));
}

function alreadyBuilt() {
    if (!fs.existsSync(stampPath) || !libraryExists()) {
        return false;
    }
    return fs.readFileSync(stampPath, "utf8").trim() === stampValue;
}

async function ensureSource() {
    fs.mkdirSync(thirdPartyDir, { recursive: true });
    if (fs.existsSync(path.join(sourceDir, "CMakeLists.txt"))) {
        log(`source ready: ${sourceDir}`);
        return;
    }
    if (!fs.existsSync(tarballPath)) {
        log(`downloading ${TAGLIB_URL}`);
        await download(TAGLIB_URL, tarballPath);
    }
    if (TAGLIB_SHA256) {
        const digest = sha256File(tarballPath);
        if (digest.toLowerCase() !== TAGLIB_SHA256.toLowerCase()) {
            throw new Error(
                `TagLib tarball sha256 mismatch: expected ${TAGLIB_SHA256}, got ${digest}`,
            );
        }
    }
    log(`extracting ${tarballPath}`);
    // Clean partial extracts.
    fs.rmSync(sourceDir, { recursive: true, force: true });
    extractTarball(tarballPath, thirdPartyDir);
    if (!fs.existsSync(path.join(sourceDir, "CMakeLists.txt"))) {
        throw new Error(`TagLib source missing after extract: ${sourceDir}`);
    }
}

function cmakeConfigureAndBuild(cmake) {
    fs.rmSync(buildDir, { recursive: true, force: true });
    fs.rmSync(depsDir, { recursive: true, force: true });
    fs.mkdirSync(buildDir, { recursive: true });
    fs.mkdirSync(depsDir, { recursive: true });

    const commonArgs = [
        `-S`, sourceDir,
        `-B`, buildDir,
        `-DCMAKE_INSTALL_PREFIX=${depsDir}`,
        `-DCMAKE_BUILD_TYPE=Release`,
        `-DBUILD_SHARED_LIBS=OFF`,
        `-DBUILD_TESTING=OFF`,
        `-DBUILD_EXAMPLES=OFF`,
        `-DBUILD_BINDINGS=OFF`,
        `-DWITH_ZLIB=OFF`,
        `-DVISIBILITY_HIDDEN=ON`,
    ];

    // Let CMake pick the default generator (VS on Windows, Ninja/Make elsewhere).
    // Avoid hard-coding "Visual Studio 17 2022" so VS 18+ hosts still work.
    log("configuring TagLib static library");
    if (process.platform === "win32") {
        // Match node-gyp Electron addons on Windows (typically /MT) + RTTI.
        commonArgs.push(
            "-A", "x64",
            "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
            "-DCMAKE_CXX_FLAGS=/EHsc /GR /MT",
        );
    }
    execFileSync(cmake, commonArgs, {
        stdio: "inherit",
        env: process.env,
    });

    log("building TagLib");
    execFileSync(cmake, [
        "--build", buildDir,
        "--config", "Release",
        "--target", "install",
        "--parallel",
    ], { stdio: "inherit", env: process.env });

    if (!libraryExists()) {
        // Some installs put libs under lib64.
        const lib64 = path.join(depsDir, "lib64");
        const lib = path.join(depsDir, "lib");
        if (fs.existsSync(lib64)) {
            fs.mkdirSync(lib, { recursive: true });
            for (const name of fs.readdirSync(lib64)) {
                fs.copyFileSync(path.join(lib64, name), path.join(lib, name));
            }
        }
    }
    if (!libraryExists()) {
        throw new Error("TagLib static library was not installed into deps/lib");
    }
    fs.writeFileSync(stampPath, `${stampValue}\n`, "utf8");
    log(`installed to ${depsDir}`);
}

async function main() {
    if (alreadyBuilt()) {
        log("deps already built; skip");
        return;
    }
    const cmake = findCmake();
    log(`using cmake: ${cmake}`);
    await ensureSource();
    cmakeConfigureAndBuild(cmake);
}

main().catch((error) => {
    console.error(`[prepare-taglib] ${error && error.stack ? error.stack : error}`);
    process.exit(1);
});
