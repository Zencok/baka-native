/**
 * Resolve, fetch, and statically build TagLib for the N-API addon.
 *
 * Version policy (default: latest):
 *   TAGLIB_VERSION=latest   → GitHub taglib/taglib releases/latest (default)
 *   TAGLIB_VERSION=<x.y.z>  → pin that release
 *   TAGLIB_SOURCE_URL=...   → override download URL (still needs version for paths)
 *
 * CLI:
 *   node prepare.cjs              # ensure static deps
 *   node prepare.cjs --resolve-only
 *     → print JSON { version, tag, tarball, url } and write third_party/.resolved.json
 */
const fs = require("node:fs");
const path = require("node:path");
const https = require("node:https");
const http = require("node:http");
const { execFileSync, spawnSync } = require("node:child_process");
const { createHash } = require("node:crypto");

const moduleRoot = __dirname;
const thirdPartyDir = path.join(moduleRoot, "third_party");
const depsDir = path.join(moduleRoot, "deps");
const buildDir = path.join(moduleRoot, "deps-build");
const stampPath = path.join(depsDir, ".taglib-build-stamp");
const resolvedMetaPath = path.join(thirdPartyDir, ".resolved.json");

// PIC is required on Linux/macOS so libtag.a can be linked into a shared .node.
const BUILD_FLAGS = process.platform === "win32"
    ? "static-nozlib-mt-rtti"
    : "static-nozlib-pic-rtti";
const resolveOnly = process.argv.includes("--resolve-only");

function log(message) {
    // Keep diagnostics on stderr so --resolve-only can emit pure JSON on stdout
    // for CI (GITHUB_OUTPUT parsing).
    console.error(`[prepare-taglib] ${message}`);
}

function authHeaders(extra = {}) {
    const token = process.env.GITHUB_TOKEN
        || process.env.GH_TOKEN
        || process.env.NATIVE_REPO_TOKEN
        || "";
    return {
        "User-Agent": "BakaMusic-prepare-taglib",
        ...extra,
        ...(token ? { Authorization: `Bearer ${token}` } : {}),
    };
}

function requestText(url, headers = {}, redirects = 0) {
    return new Promise((resolve, reject) => {
        const get = url.startsWith("https:") ? https.get : http.get;
        const req = get(url, {
            headers: authHeaders(headers),
            timeout: 60_000,
        }, (response) => {
            if (
                response.statusCode >= 300
                && response.statusCode < 400
                && response.headers.location
                && redirects < 8
            ) {
                response.resume();
                const next = new URL(response.headers.location, url).toString();
                // Preserve final URL for tag parsing on redirect-only flows.
                requestText(next, headers, redirects + 1).then(
                    (result) => resolve({ ...result, finalUrl: next }),
                    reject,
                );
                return;
            }
            const chunks = [];
            response.on("data", (chunk) => chunks.push(chunk));
            response.on("end", () => {
                const body = Buffer.concat(chunks).toString("utf8");
                resolve({
                    status: response.statusCode,
                    body,
                    finalUrl: url,
                });
            });
        });
        req.on("timeout", () => req.destroy(new Error(`timeout ${url}`)));
        req.on("error", reject);
    });
}

async function requestJson(url) {
    const response = await requestText(url, {
        Accept: "application/vnd.github+json",
    });
    if (response.status !== 200) {
        throw new Error(
            `HTTP ${response.status} for ${url}: ${response.body.slice(0, 200)}`,
        );
    }
    return JSON.parse(response.body);
}

/**
 * Fallback when GitHub API is rate-limited: follow the HTML releases/latest redirect.
 */
async function resolveLatestViaRedirect() {
    const response = await requestText(
        "https://github.com/taglib/taglib/releases/latest",
        { Accept: "text/html" },
    );
    const finalUrl = response.finalUrl || "";
    const match = finalUrl.match(/\/taglib\/taglib\/releases\/tag\/(v?[\d.]+)/i)
        || response.body.match(/\/taglib\/taglib\/releases\/tag\/(v?[\d.]+)/i);
    if (!match) {
        throw new Error(`Could not parse latest TagLib tag from ${finalUrl}`);
    }
    const tag = match[1].startsWith("v") ? match[1] : `v${match[1]}`;
    const version = normalizeVersion(tag);
    const tarball = `taglib-${version}.tar.gz`;
    return {
        version,
        tag,
        tarball,
        url: `https://github.com/taglib/taglib/releases/download/${tag}/${tarball}`,
        sha256: process.env.TAGLIB_SHA256 || "",
        source: "latest-redirect",
        publishedAt: null,
    };
}

function normalizeVersion(input) {
    return String(input || "").trim().replace(/^v/i, "");
}

/**
 * Resolve which TagLib release to build.
 * Default: GitHub releases/latest for taglib/taglib.
 */
async function resolveTaglibRelease() {
    const requested = (process.env.TAGLIB_VERSION || "latest").trim();
    const explicitUrl = process.env.TAGLIB_SOURCE_URL || "";
    const sha256 = process.env.TAGLIB_SHA256 || "";

    if (requested && requested.toLowerCase() !== "latest") {
        const version = normalizeVersion(requested);
        const tag = `v${version}`;
        const tarball = `taglib-${version}.tar.gz`;
        return {
            version,
            tag,
            tarball,
            url: explicitUrl
                || `https://github.com/taglib/taglib/releases/download/${tag}/${tarball}`,
            sha256,
            source: "pin",
        };
    }

    log("resolving TagLib latest from GitHub releases/latest");
    try {
        const release = await requestJson(
            "https://api.github.com/repos/taglib/taglib/releases/latest",
        );
        const tag = release.tag_name || "";
        const version = normalizeVersion(tag);
        if (!version) {
            throw new Error("Could not parse latest TagLib release tag");
        }

        const tarball = `taglib-${version}.tar.gz`;
        const assets = Array.isArray(release.assets) ? release.assets : [];
        const asset = assets.find((item) =>
            item.name === tarball
            || item.name === `taglib-${version}.tar.gz`
            || /\.tar\.gz$/i.test(item.name || ""));

        const url = explicitUrl
            || asset?.browser_download_url
            || `https://github.com/taglib/taglib/releases/download/${tag}/${tarball}`;

        return {
            version,
            tag,
            tarball: asset?.name || tarball,
            url,
            sha256,
            source: "latest",
            publishedAt: release.published_at || null,
        };
    } catch (error) {
        log(`API latest failed (${error.message || error}); trying HTML redirect fallback`);
        const fallback = await resolveLatestViaRedirect();
        if (explicitUrl) {
            fallback.url = explicitUrl;
        }
        if (sha256) {
            fallback.sha256 = sha256;
        }
        return fallback;
    }
}

function stampValueFor(version) {
    return `taglib-${version}-${BUILD_FLAGS}`;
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
                path.join(
                    installPath,
                    "Common7",
                    "IDE",
                    "CommonExtensions",
                    "Microsoft",
                    "CMake",
                    "bin",
                    "cmake.exe",
                ),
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

function alreadyBuilt(stampValue) {
    if (!fs.existsSync(stampPath) || !libraryExists()) {
        return false;
    }
    return fs.readFileSync(stampPath, "utf8").trim() === stampValue;
}

async function ensureSource(resolved) {
    const sourceDir = path.join(thirdPartyDir, `taglib-${resolved.version}`);
    const tarballPath = path.join(thirdPartyDir, resolved.tarball);

    fs.mkdirSync(thirdPartyDir, { recursive: true });
    if (fs.existsSync(path.join(sourceDir, "CMakeLists.txt"))) {
        log(`source ready: ${sourceDir}`);
        return { sourceDir, tarballPath };
    }
    if (!fs.existsSync(tarballPath)) {
        log(`downloading ${resolved.url}`);
        await download(resolved.url, tarballPath);
    }
    if (resolved.sha256) {
        const digest = sha256File(tarballPath);
        if (digest.toLowerCase() !== resolved.sha256.toLowerCase()) {
            throw new Error(
                `TagLib tarball sha256 mismatch: expected ${resolved.sha256}, got ${digest}`,
            );
        }
    }
    log(`extracting ${tarballPath}`);
    fs.rmSync(sourceDir, { recursive: true, force: true });
    extractTarball(tarballPath, thirdPartyDir);
    if (!fs.existsSync(path.join(sourceDir, "CMakeLists.txt"))) {
        // Some archives nest differently; try to locate CMakeLists.
        const entries = fs.readdirSync(thirdPartyDir, { withFileTypes: true })
            .filter((entry) => entry.isDirectory() && entry.name.startsWith("taglib-"));
        for (const entry of entries) {
            const candidate = path.join(thirdPartyDir, entry.name);
            if (fs.existsSync(path.join(candidate, "CMakeLists.txt"))) {
                if (candidate !== sourceDir) {
                    fs.rmSync(sourceDir, { recursive: true, force: true });
                    fs.renameSync(candidate, sourceDir);
                }
                break;
            }
        }
    }
    if (!fs.existsSync(path.join(sourceDir, "CMakeLists.txt"))) {
        throw new Error(`TagLib source missing after extract: ${sourceDir}`);
    }
    return { sourceDir, tarballPath };
}

function cmakeConfigureAndBuild(cmake, sourceDir, stampValue) {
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

    log("configuring TagLib static library");
    if (process.platform === "win32") {
        commonArgs.push(
            "-A", "x64",
            "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
            "-DCMAKE_CXX_FLAGS=/EHsc /GR /MT",
        );
    } else {
        // node-gyp produces a shared module; static TagLib must be PIC.
        commonArgs.push(
            "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
            "-DCMAKE_CXX_FLAGS=-fPIC -fexceptions -frtti",
            "-DCMAKE_C_FLAGS=-fPIC",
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

function writeResolvedMeta(resolved, stampValue) {
    fs.mkdirSync(thirdPartyDir, { recursive: true });
    const payload = {
        ...resolved,
        stamp: stampValue,
        buildFlags: BUILD_FLAGS,
        resolvedAt: new Date().toISOString(),
    };
    fs.writeFileSync(resolvedMetaPath, `${JSON.stringify(payload, null, 2)}\n`, "utf8");
    return payload;
}

async function main() {
    const resolved = await resolveTaglibRelease();
    const stampValue = stampValueFor(resolved.version);
    const meta = writeResolvedMeta(resolved, stampValue);

    log(
        `TagLib ${resolved.version} (${resolved.source}) `
        + `tag=${resolved.tag} stamp=${stampValue}`,
    );

    if (resolveOnly) {
        process.stdout.write(`${JSON.stringify(meta)}\n`);
        return;
    }

    if (alreadyBuilt(stampValue)) {
        log("deps already built; skip");
        return;
    }

    const cmake = findCmake();
    log(`using cmake: ${cmake}`);
    const { sourceDir } = await ensureSource(resolved);
    cmakeConfigureAndBuild(cmake, sourceDir, stampValue);
}

main().catch((error) => {
    console.error(`[prepare-taglib] ${error && error.stack ? error.stack : error}`);
    process.exit(1);
});
