/**
 * Package dist/<platform-arch>/*.node into a release archive + fragment JSON.
 */
const crypto = require("node:crypto");
const fs = require("node:fs");
const path = require("node:path");
const { spawnSync } = require("node:child_process");

const root = path.resolve(__dirname, "..");
const platformKey = process.env.NATIVE_PLATFORM_KEY || `${process.platform}-${process.arch}`;
const distDir = path.join(root, "dist", platformKey);
const releaseDir = path.join(root, "release-assets");
const requiredModules = (process.env.NATIVE_MODULES || "qmc2,ence,taglib")
    .split(",")
    .map((name) => name.trim())
    .filter(Boolean);

const electronVersion = process.env.ELECTRON_VERSION
    || require(path.join(root, "package.json")).devDependencies.electron.replace(/^[^\d]*/, "");

function assert(condition, message) {
    if (!condition) {
        throw new Error(message);
    }
}

function sha256File(filePath) {
    return crypto.createHash("sha256").update(fs.readFileSync(filePath)).digest("hex");
}

function archiveName() {
    if (process.platform === "win32") {
        return `baka-native-${platformKey}.7z`;
    }
    return `baka-native-${platformKey}.tar.xz`;
}

function packageArchive(preferredArchivePath) {
    fs.mkdirSync(releaseDir, { recursive: true });
    fs.rmSync(preferredArchivePath, { force: true });

    if (process.platform === "win32") {
        // Prefer 7z if present; otherwise zip via tar (Windows 10+).
        const sevenZip = [
            process.env.SEVEN_ZIP,
            "C:\\Program Files\\7-Zip\\7z.exe",
            "C:\\Program Files (x86)\\7-Zip\\7z.exe",
        ].find((candidate) => candidate && fs.existsSync(candidate));

        if (sevenZip && preferredArchivePath.toLowerCase().endsWith(".7z")) {
            const result = spawnSync(sevenZip, ["a", "-t7z", "-mx=9", preferredArchivePath, "*.node"], {
                cwd: distDir,
                encoding: "utf8",
                windowsHide: true,
            });
            assert(result.status === 0, `7z failed: ${result.stderr || result.stdout}`);
            return preferredArchivePath;
        }

        const zipPath = preferredArchivePath.replace(/\.7z$/i, ".zip");
        fs.rmSync(zipPath, { force: true });
        const result = spawnSync(
            "tar",
            ["-a", "-cf", zipPath, ...requiredModules.map((m) => `${m}.node`)],
            {
                cwd: distDir,
                encoding: "utf8",
                windowsHide: true,
            },
        );
        assert(result.status === 0, `tar zip failed: ${result.stderr || result.stdout}`);
        return zipPath;
    }

    const result = spawnSync(
        "tar",
        ["-cJf", preferredArchivePath, ...requiredModules.map((m) => `${m}.node`)],
        {
            cwd: distDir,
            encoding: "utf8",
        },
    );
    assert(result.status === 0, `tar failed: ${result.stderr || result.stdout}`);
    return preferredArchivePath;
}

function main() {
    assert(fs.existsSync(distDir), `dist missing: ${distDir}`);
    for (const name of requiredModules) {
        assert(fs.existsSync(path.join(distDir, `${name}.node`)), `missing ${name}.node`);
    }

    const targetArchive = packageArchive(path.join(releaseDir, archiveName()));
    assert(fs.existsSync(targetArchive), `archive not created: ${targetArchive}`);

    const modules = {};
    for (const name of requiredModules) {
        const filePath = path.join(distDir, `${name}.node`);
        const stat = fs.statSync(filePath);
        modules[name] = {
            file: `${name}.node`,
            sha256: sha256File(filePath),
            size: stat.size,
        };
    }

    const fragment = {
        platform: platformKey,
        electron: electronVersion,
        nodeModuleVersion: process.versions.modules,
        napi: process.versions.napi || null,
        archive: {
            file: path.basename(targetArchive),
            sha256: sha256File(targetArchive),
            size: fs.statSync(targetArchive).size,
        },
        modules,
        builtAt: new Date().toISOString(),
    };

    const fragmentPath = path.join(releaseDir, `fragment-${platformKey}.json`);
    fs.writeFileSync(fragmentPath, `${JSON.stringify(fragment, null, 2)}\n`, "utf8");
    console.log(`[package-platform] archive=${path.basename(targetArchive)}`);
    console.log(`[package-platform] fragment=${path.basename(fragmentPath)}`);
    console.log(`[package-platform] sha256=${fragment.archive.sha256}`);
}

main();
