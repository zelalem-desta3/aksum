import assert from 'node:assert/strict';
import { execFile } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { promisify } from 'node:util';
import { createRegistryApp } from '../tools/pkg_registry/server';

const execFileAsync = promisify(execFile);

test('HTTP Package Registry E2E: Ed25519 publish, search, verified download, and tamper rejection', async () => {
  const rootTmp = fs.mkdtempSync(path.join(os.tmpdir(), 'aksum_reg_e2e_'));
  const regDataDir = path.join(rootTmp, 'reg_data');
  const keysDir = path.join(rootTmp, 'keys');
  const libDir = path.join(rootTmp, 'geez_vec');
  const appDir = path.join(rootTmp, 'consumer_app');
  const aksumBin = path.resolve(process.cwd(), 'c-compiler/build/aksum');
  const stdDir = path.resolve(process.cwd(), 'lib/std');

  fs.mkdirSync(path.join(libDir, 'src'), { recursive: true });
  fs.mkdirSync(path.join(appDir, 'src'), { recursive: true });

  fs.writeFileSync(
    path.join(libDir, 'aksum.toml'),
    '[package]\nname = "geez_vec"\nversion = "1.2.3"\nentry = "src/lib.ak"\nlib = "src/lib.ak"\ndescription = "Vector helper package"\nlicense = "MIT"\n',
    'utf8',
  );
  fs.writeFileSync(
    path.join(libDir, 'src/lib.ak'),
    'func vec_dot2(x1: int, y1: int, x2: int, y2: int): int {\n    return x1 * x2 + y1 * y2;\n}\n',
    'utf8',
  );

  const app = createRegistryApp(regDataDir);
  const server = http.createServer(app);
  await new Promise<void>((resolve) => server.listen(0, '127.0.0.1', () => resolve()));

  try {
    const addr = server.address();
    assert.ok(addr && typeof addr === 'object');
    const regUrl = `http://127.0.0.1:${addr.port}`;

    // 1. Keygen + Ed25519 publish over HTTP
    await execFileAsync(aksumBin, ['pkg', 'keygen', '--name', 'regpub', '--keys-dir', keysDir], {
      cwd: libDir,
      encoding: 'utf8',
    });
    const { stdout: pubOut } = await execFileAsync(
      aksumBin,
      ['pkg', 'publish', '--registry', regUrl, '--key', path.join(keysDir, 'regpub.key'), '--keys-dir', keysDir],
      { cwd: libDir, encoding: 'utf8' },
    );
    assert.match(pubOut, /Published geez_vec@1\.2\.3/);
    assert.ok(fs.existsSync(path.join(regDataDir, 'packages/geez_vec/1.2.3/package.akpkg')));
    assert.ok(fs.existsSync(path.join(regDataDir, 'packages/geez_vec/1.2.3/package.akpkg.sig')));

    // 2. Search via CLI against live registry
    const { stdout: searchOut } = await execFileAsync(aksumBin, ['pkg', 'search', 'geez', '--registry', regUrl], {
      cwd: rootTmp,
      encoding: 'utf8',
    });
    assert.match(searchOut, /geez_vec@1\.2\.3/);

    // 3. Negative: untrusted consumer rejects downloaded archive
    fs.writeFileSync(
      path.join(appDir, 'aksum.toml'),
      '[package]\nname = "consumer_app"\nversion = "0.1.0"\nentry = "src/main.ak"\n',
      'utf8',
    );
    const untrustedKeys = path.join(rootTmp, 'empty_keys');
    fs.mkdirSync(untrustedKeys, { recursive: true });
    await assert.rejects(
      execFileAsync(
        aksumBin,
        ['pkg', 'add', 'geez_vec', '--registry', regUrl, '--keys-dir', untrustedKeys],
        { cwd: appDir, encoding: 'utf8' },
      ),
    );

    // 4. Positive: trusted consumer installs, verifies Ed25519 + SHA-256, builds, and executes
    const { stdout: addOut } = await execFileAsync(
      aksumBin,
      ['pkg', 'add', 'geez_vec', '--registry', regUrl, '--keys-dir', keysDir],
      { cwd: appDir, encoding: 'utf8' },
    );
    assert.match(addOut, /signed\+trusted/);
    const lockTxt = fs.readFileSync(path.join(appDir, 'aksum.lock'), 'utf8');
    assert.match(lockTxt, /sig_verified = true/);

    fs.writeFileSync(
      path.join(appDir, 'src/main.ak'),
      'import "geez_vec"\nfunc main(): int {\n    return vec_dot2(3, 4, 5, 6);\n}\n',
      'utf8',
    );
    const binOut = path.join(appDir, 'consumer_bin');
    await execFileAsync(aksumBin, ['build', path.join(appDir, 'src/main.ak'), '-o', binOut, '--std-dir', stdDir], {
      cwd: appDir,
    });
    let exitCode = 0;
    try {
      await execFileAsync(binOut, [], { cwd: appDir });
    } catch (e: unknown) {
      exitCode = (e as { code?: number }).code ?? -1;
    }
    assert.equal(exitCode, 39);

    // 5. Negative security checks on registry HTTP endpoints
    const badRes = await fetch(`${regUrl}/api/v1/packages/publish`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        name: '../evil',
        version: '1.0.0',
        archiveBase64: Buffer.alloc(1024, 1).toString('base64'),
        sigText: 'alg=ed25519',
        pubText: 'pub_hex=00',
      }),
    });
    assert.equal(badRes.status, 400);

    const sigText = fs.readFileSync(path.join(regDataDir, 'packages/geez_vec/1.2.3/package.akpkg.sig'), 'utf8');
    const pubText = fs.readFileSync(path.join(regDataDir, 'packages/geez_vec/1.2.3/publisher.pub'), 'utf8');
    const archB64 = fs.readFileSync(path.join(regDataDir, 'packages/geez_vec/1.2.3/package.akpkg')).toString('base64');
    const forgedSig = sigText.replace(/sig_hex=([0-9a-f]{4})/, (_m, p) =>
      p === '0000' ? 'sig_hex=ffff' : 'sig_hex=0000',
    );
    const tamperRes = await fetch(`${regUrl}/api/v1/packages/publish`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        name: 'geez_vec',
        version: '1.2.4',
        archiveBase64: archB64,
        sigText: forgedSig,
        pubText,
      }),
    });
    assert.equal(tamperRes.status, 400);

    // 6. Immutability: republishing geez_vec@1.2.3 must return 409 Conflict
    const dupRes = await fetch(`${regUrl}/api/v1/packages/publish`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        name: 'geez_vec',
        version: '1.2.3',
        archiveBase64: archB64,
        sigText,
        pubText,
      }),
    });
    assert.equal(dupRes.status, 409);

    // 7. TOFU key continuity: publishing geez_vec@1.2.4 with a different Ed25519 key must return 403 Forbidden
    await execFileAsync(aksumBin, ['pkg', 'keygen', '--name', 'attacker', '--keys-dir', keysDir], {
      cwd: libDir,
      encoding: 'utf8',
    });
    fs.writeFileSync(
      path.join(libDir, 'aksum.toml'),
      '[package]\nname = "geez_vec"\nversion = "1.2.4"\nentry = "src/lib.ak"\nlib = "src/lib.ak"\ndescription = "Vector helper package"\nlicense = "MIT"\n',
      'utf8',
    );
    await assert.rejects(
      execFileAsync(
        aksumBin,
        ['pkg', 'publish', '--registry', regUrl, '--key', path.join(keysDir, 'attacker.key'), '--keys-dir', keysDir],
        { cwd: libDir, encoding: 'utf8' },
      ),
      /403|fingerprint mismatch/i,
    );

    // 8. Yanking geez_vec@1.2.3 omits it from search, updates metadata.json, returns 410 on download, and blocks CLI add
    const yankRes = await fetch(`${regUrl}/api/v1/packages/geez_vec/1.2.3/yank`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ yanked: true }),
    });
    assert.equal(yankRes.status, 200);
    const metaJson = JSON.parse(
      fs.readFileSync(path.join(regDataDir, 'packages/geez_vec/1.2.3/metadata.json'), 'utf8'),
    ) as { yanked?: boolean };
    assert.equal(metaJson.yanked, true);

    const searchDefault = await (await fetch(`${regUrl}/api/v1/packages?q=geez`)).json() as { count: number };
    assert.equal(searchDefault.count, 0);
    const searchAll = await (await fetch(`${regUrl}/api/v1/packages?q=geez&includeYanked=true`)).json() as { count: number };
    assert.equal(searchAll.count, 1);

    const dlYanked = await fetch(`${regUrl}/api/v1/packages/geez_vec/1.2.3/download`);
    assert.equal(dlYanked.status, 410);

    const appDir2 = path.join(rootTmp, 'consumer_yank');
    fs.mkdirSync(path.join(appDir2, 'src'), { recursive: true });
    fs.writeFileSync(
      path.join(appDir2, 'aksum.toml'),
      '[package]\nname = "consumer_yank"\nversion = "0.1.0"\nentry = "src/main.ak"\n',
      'utf8',
    );
    await assert.rejects(
      execFileAsync(
        aksumBin,
        ['pkg', 'add', 'geez_vec', '--registry', regUrl, '--keys-dir', keysDir],
        { cwd: appDir2, encoding: 'utf8' },
      ),
    );
  } finally {
    await new Promise<void>((resolve) => server.close(() => resolve()));
    fs.rmSync(rootTmp, { recursive: true, force: true });
  }
});
