/**
 * Assemble native-manifest-v1.json from per-platform fragment JSON files.
 *
 * Usage:
 *   node scripts/assemble-manifest.cjs \
 *     --release=native-electron-43.2.0-<sha> \
 *     --fragments-dir=release-assets \
 *     --out=release-assets/native-manifest-v1.json
 */
const fs = require("node:fs");
const path = require("node:path");
const { execFileSync } = require("node:child_process");

const root = path.resolve(__dirname, "..");
const requiredTargets = [
    "win32-x64",
    "darwin-x64",
    "darwin-arm64",
    "linux-x64",
    "linux-arm64",
];
const requiredModules = ["qmc2", "ence", "taglib", "transcode", "smtc"];

function readArg(name, fallback) {
    const prefix = `--${name}=`;
    const hit = process.argv.find((arg) => arg.startsWith(prefix));
    return hit ? hit.slice(prefix.length) : fallback;
}

function assert(condition, message) {
    if (!condition) {
        throw new Error(message);
    }
}

function gitSha() {
    try {
        return execFileSync("git", ["rev-parse", "HEAD"], {
            cwd: root,
            encoding: "utf8",
        }).trim();
    } catch {
        return "unknown";
    }
}

function main() {
    const release = readArg("release", process.env.NATIVE_RELEASE || "");
    assert(release, "--release= or NATIVE_RELEASE is required");
    const fragmentsDir = path.resolve(readArg("fragments-dir", path.join(root, "release-assets")));
    const outPath = path.resolve(
        readArg("out", path.join(fragmentsDir, "native-manifest-v1.json")),
    );
    const repository = readArg("repository", "Zencok/baka-native");
    const electronVersion = readArg(
        "electron",
        require(path.join(root, "package.json")).devDependencies.electron.replace(/^[^\d]*/, ""),
    );

    const platforms = {};
    let taglibVersion = readArg("taglib", process.env.TAGLIB_RESOLVED_VERSION || "");
    for (const target of requiredTargets) {
        const fragmentPath = path.join(fragmentsDir, `fragment-${target}.json`);
        assert(fs.existsSync(fragmentPath), `missing fragment: ${fragmentPath}`);
        const fragment = JSON.parse(fs.readFileSync(fragmentPath, "utf8"));
        assert(fragment.platform === target, `fragment platform mismatch for ${target}`);
        assert(fragment.electron === electronVersion,
            `electron mismatch for ${target}: ${fragment.electron} != ${electronVersion}`);
        assert(fragment.archive && fragment.archive.sha256 && fragment.archive.file,
            `invalid archive metadata for ${target}`);
        for (const mod of requiredModules) {
            assert(fragment.modules?.[mod]?.sha256, `missing module ${mod} in ${target}`);
        }
        if (fragment.taglib) {
            if (!taglibVersion) {
                taglibVersion = String(fragment.taglib);
            } else {
                assert(
                    String(fragment.taglib) === String(taglibVersion),
                    `taglib version mismatch on ${target}: ${fragment.taglib} != ${taglibVersion}`,
                );
            }
        }
        platforms[target] = {
            url: `https://github.com/${repository}/releases/download/${release}/${fragment.archive.file}`,
            sha256: fragment.archive.sha256,
            size: fragment.archive.size,
            status: "verified",
            nodeModuleVersion: fragment.nodeModuleVersion,
            modules: fragment.modules,
        };
    }
    assert(taglibVersion, "taglib version missing from fragments / env");

    const manifest = {
        schemaVersion: 1,
        complete: true,
        phase: "complete",
        release,
        repository,
        electron: electronVersion,
        taglib: taglibVersion,
        taglibPolicy: "latest-at-build",
        modules: requiredModules,
        sourceCommit: gitSha(),
        license: "AGPL-3.0-only",
        platforms,
        generatedAt: new Date().toISOString(),
    };

    fs.mkdirSync(path.dirname(outPath), { recursive: true });
    fs.writeFileSync(outPath, `${JSON.stringify(manifest, null, 2)}\n`, "utf8");
    console.log(`[assemble-manifest] wrote ${outPath}`);
}

main();
