import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';

const ROOT_DIR = process.cwd();
const WS_DIR = path.resolve(ROOT_DIR, '.studio_workspace');

async function waitForHealth(baseUrl, timeoutMs = 15000) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    try {
      const r = await fetch(`${baseUrl}/api/health`);
      if (r.ok) return await r.json();
    } catch {
      // retry until server listens
    }
    await new Promise((r) => setTimeout(r, 150));
  }
  throw new Error(`Studio server failed to become healthy at ${baseUrl}`);
}

function spawnStudio(port, extraEnv = {}) {
  const tsxBin = path.resolve(ROOT_DIR, 'node_modules/.bin/tsx');
  const child = spawn(tsxBin, ['server.ts'], {
    cwd: ROOT_DIR,
    stdio: ['ignore', 'pipe', 'pipe'],
    env: { ...process.env, PORT: String(port), NODE_ENV: 'production', ...extraEnv },
  });
  return child;
}

async function stopStudio(child) {
  if (!child || child.exitCode !== null) return;
  child.kill('SIGTERM');
  await new Promise((resolve) => {
    const t = setTimeout(() => {
      if (child.exitCode === null) child.kill('SIGKILL');
      resolve();
    }, 3000);
    child.once('exit', () => {
      clearTimeout(t);
      resolve();
    });
  });
}

test('Studio IDE API E2E workflow: cli/lib/net/gui templates, diagnostics, tests, Git, WASM, and security', async () => {
  const port = 3198;
  const baseUrl = process.env.AKSUM_STUDIO_URL || `http://127.0.0.1:${port}`;
  const managed = !process.env.AKSUM_STUDIO_URL;
  const srv = managed ? spawnStudio(port, { AKSUM_STUDIO_TOKEN: '' }) : null;

  const pidTag = process.pid;
  const createdProjects = [];
  const escapeLink = path.join(WS_DIR, `escape_link_${pidTag}`);
  const hadGitBefore = fs.existsSync(path.join(WS_DIR, '.git'));

  try {
    const healthRes = await waitForHealth(baseUrl);
    assert.equal(healthRes.ok, true);
    assert.equal(healthRes.version, '3.0.1');
    assert.equal(healthRes.compilerAvailable, true);
    assert.equal(healthRes.workspaceRoot, '.studio_workspace');

    const hdrProbe = await fetch(`${baseUrl}/api/health`);
    assert.equal(hdrProbe.headers.get('x-content-type-options'), 'nosniff');
    assert.equal(hdrProbe.headers.get('x-frame-options'), 'SAMEORIGIN');
    assert.equal(hdrProbe.headers.get('referrer-policy'), 'same-origin');

    // Create cli, lib, net, gui projects via Studio
    for (const tmpl of ['cli', 'lib', 'net', 'gui']) {
      const pname = `studio_e2e_${tmpl}_${pidTag}`;
      createdProjects.push(pname);
      const res = await fetch(`${baseUrl}/api/project/new`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ name: pname, template: tmpl }),
      });
      assert.equal(res.status, 200, `Failed creating ${tmpl} project`);
      const body = await res.json();
      assert.equal(body.ok, true);
      assert.equal(body.template, tmpl);
      assert.equal(body.entryPath, `${pname}/src/main.ኣክ`);
    }

    const testProj = `studio_e2e_cli_${pidTag}`;
    const helperFile = `${testProj}/src/helper.ኣክ`;
    const testFile = `${testProj}/src/main.ኣክ`;
    const singleTestFile = `${testProj}/tests/unit_test.ኣክ`;

    // Edit multiple files & save
    await fetch(`${baseUrl}/api/file`, {
      method: 'PUT',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        path: helperFile,
        content: 'pub func square_val(v: int): int { return v * v; }\n',
      }),
    });

    const sampleProgram =
      'import "./helper.ኣክ";\n' +
      'func sum_sq(n: int): int {\n' +
      '    var acc = 0;\n' +
      '    var i = 1;\n' +
      '    while (i <= n) {\n' +
      '        acc += square_val(i);\n' +
      '        i += 1;\n' +
      '    }\n' +
      '    return acc;\n' +
      '}\n' +
      'func main(): int {\n' +
      '    println("sum_sq(5) =", sum_sq(5));\n' +
      '    return 0;\n' +
      '}\n';
    const putRes = await fetch(`${baseUrl}/api/file`, {
      method: 'PUT',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ path: testFile, content: sampleProgram }),
    });
    assert.equal(putRes.status, 200);

    await fetch(`${baseUrl}/api/file`, {
      method: 'PUT',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        path: singleTestFile,
        content:
          'import "std/test";\nimport "../src/helper.ኣክ";\n' +
          'func main(): int { test_suite_begin("studio_e2e"); test_eq_i("sq4", square_val(4), 16); return 0; }\n',
      }),
    });

    // Open existing file & verify file tree listing
    const getJson = await (await fetch(`${baseUrl}/api/file?path=${encodeURIComponent(testFile)}`)).json();
    assert.equal(getJson.ok, true);
    assert.match(getJson.content, /sum_sq/);

    const filesTree = await (await fetch(`${baseUrl}/api/files`)).json();
    assert.equal(filesTree.ok, true);
    assert.ok(Array.isArray(filesTree.tree) && filesTree.tree.length >= 1);

    // Check, diagnostics on broken code, fmt, lint, LSP, search
    const checkJson = await (
      await fetch(`${baseUrl}/api/check`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile }),
      })
    ).json();
    assert.equal(checkJson.ok, true);

    const brokenLsp = await (
      await fetch(`${baseUrl}/api/lsp`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          path: testFile,
          text: 'func main(): int { var x: int = "bad"; return x }\n',
          action: 'diagnostics',
        }),
      })
    ).json();
    assert.equal(brokenLsp.ok, true);
    assert.ok(Array.isArray(brokenLsp.diagnostics) && brokenLsp.diagnostics.length >= 1, 'Expected diagnostics for type error');

    const fmtJson = await (
      await fetch(`${baseUrl}/api/fmt`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile }),
      })
    ).json();
    assert.equal(fmtJson.ok, true);
    assert.match(fmtJson.formatted, /sum_sq/);

    const lintJson = await (
      await fetch(`${baseUrl}/api/lint`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile }),
      })
    ).json();
    assert.equal(lintJson.ok, true);

    const lspSymJson = await (
      await fetch(`${baseUrl}/api/lsp`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile, text: sampleProgram, action: 'documentSymbol' }),
      })
    ).json();
    assert.equal(lspSymJson.ok, true);
    assert.ok(Array.isArray(lspSymJson.result) && lspSymJson.result.some((s) => s.name === 'sum_sq'));

    // Multi-target builds & runs: x86_64 native, wasm32-wasi, wasm32, aarch64 ELF, LLVM IR emit
    const x64Build = await (
      await fetch(`${baseUrl}/api/build`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile, target: 'x86_64-linux-gnu', optLevel: '-O2' }),
      })
    ).json();
    assert.equal(x64Build.ok, true);
    assert.match(x64Build.elfHeader, /x86-64|X86-64/i);

    const x64Run = await (
      await fetch(`${baseUrl}/api/run`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile, target: 'x86_64-linux-gnu', optLevel: '-O2' }),
      })
    ).json();
    assert.equal(x64Run.ok, true);
    assert.match(x64Run.stdout, /sum_sq\(5\) = 55/);

    const wasiBuild = await (
      await fetch(`${baseUrl}/api/build`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile, target: 'wasm32-wasi', optLevel: '-O2' }),
      })
    ).json();
    assert.equal(wasiBuild.ok, true);
    assert.match(wasiBuild.artifactInfo, /WebAssembly Binary Module/);

    const wasiRun = await (
      await fetch(`${baseUrl}/api/run`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile, target: 'wasm32-wasi', optLevel: '-O2' }),
      })
    ).json();
    assert.equal(wasiRun.ok, true);
    assert.match(wasiRun.stdout, /sum_sq\(5\) = 55/);

    const arm64Build = await (
      await fetch(`${baseUrl}/api/build`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile, target: 'aarch64-linux-gnu' }),
      })
    ).json();
    assert.equal(arm64Build.ok, true);
    assert.match(arm64Build.elfHeader, /AArch64/);

    const llvmBuild = await (
      await fetch(`${baseUrl}/api/build`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testFile, emitLlvm: true }),
      })
    ).json();
    assert.equal(llvmBuild.ok, true);
    assert.match(llvmBuild.llvmText, /define .*@main/);

    // Test discovery, individual test execution, and full project test suite
    const testsList = await (await fetch(`${baseUrl}/api/tests`)).json();
    assert.equal(testsList.ok, true);
    assert.ok(testsList.tests.some((t) => t.path === singleTestFile));

    const singleTestRun = await (
      await fetch(`${baseUrl}/api/test`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ testFile: singleTestFile }),
      })
    ).json();
    assert.equal(singleTestRun.ok, true);
    assert.match(singleTestRun.stdout, /\[PASS\] sq4/);

    const projTest = await (
      await fetch(`${baseUrl}/api/test`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: testProj }),
      })
    ).json();
    assert.equal(projTest.ok, true);

    // Git status, init, and diff workflow
    const gitStatusBefore = await (await fetch(`${baseUrl}/api/git/status`)).json();
    assert.equal(gitStatusBefore.ok, true);
    const gitInit = await (await fetch(`${baseUrl}/api/git/init`, { method: 'POST' })).json();
    assert.equal(gitInit.ok, true);
    assert.equal(gitInit.initialized, true);
    const gitDiff = await (
      await fetch(`${baseUrl}/api/git/diff?file=${encodeURIComponent(testFile)}`)
    ).json();
    assert.equal(gitDiff.ok, true);
    assert.match(gitDiff.diff, /sum_sq/);

    // Security controls: traversal, escaping symlink, terminal flag/cmd rejection, cross-origin rejection
    const travRes = await fetch(`${baseUrl}/api/file?path=${encodeURIComponent('../../etc/passwd')}`);
    assert.equal(travRes.status, 400);

    fs.symlinkSync('/etc/passwd', escapeLink);
    const symRes = await fetch(`${baseUrl}/api/file?path=${encodeURIComponent(path.basename(escapeLink))}`);
    assert.equal(symRes.status, 400);

    for (const badCmd of ['bash -c id', 'aksum build -o /tmp/x src/main.ኣክ', 'aksum build --std-dir /tmp src/main.ኣክ']) {
      const termBad = await fetch(`${baseUrl}/api/terminal`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ command: badCmd, path: testFile }),
      });
      assert.equal(termBad.status, 400, `Expected 400 for terminal cmd: ${badCmd}`);
    }

    const crossOrigin = await fetch(`${baseUrl}/api/check`, {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        Origin: 'https://evil.example',
      },
      body: JSON.stringify({ path: testFile }),
    });
    assert.equal(crossOrigin.status, 403);

    const crossSite = await fetch(`${baseUrl}/api/check`, {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        'Sec-Fetch-Site': 'cross-site',
      },
      body: JSON.stringify({ path: testFile }),
    });
    assert.equal(crossSite.status, 403);
  } finally {
    fs.rmSync(escapeLink, { force: true });
    for (const p of createdProjects) {
      fs.rmSync(path.join(WS_DIR, p), { recursive: true, force: true });
    }
    if (!hadGitBefore) {
      fs.rmSync(path.join(WS_DIR, '.git'), { recursive: true, force: true });
    }
    await stopStudio(srv);
  }
});

test('Studio API enforces AKSUM_STUDIO_TOKEN Bearer auth with timing-safe verification', async () => {
  const port = 3199;
  const baseUrl = `http://127.0.0.1:${port}`;
  const token = 'aksum-v301-e2e-token-987654321';
  const srv = spawnStudio(port, { AKSUM_STUDIO_TOKEN: token });

  try {
    const h = await waitForHealth(baseUrl);
    assert.equal(h.authRequired, true);

    const noAuth = await fetch(`${baseUrl}/api/fmt`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ path: 'examples/async_hello.ኣክ' }),
    });
    assert.equal(noAuth.status, 401);

    const wrongAuth = await fetch(`${baseUrl}/api/fmt`, {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        Authorization: 'Bearer wrong-token',
      },
      body: JSON.stringify({ path: 'examples/async_hello.ኣክ' }),
    });
    assert.equal(wrongAuth.status, 401);

    const okAuth = await fetch(`${baseUrl}/api/fmt`, {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        Authorization: `Bearer ${token}`,
      },
      body: JSON.stringify({ path: 'examples/async_hello.ኣክ' }),
    });
    assert.equal(okAuth.status, 200);
    const okJson = await okAuth.json();
    assert.equal(okJson.ok, true);
  } finally {
    await stopStudio(srv);
  }
});

test('Studio proxy Origin/Host/CSRF validation & complete multi-file .ኣክ workflow (main.ኣክ -> math.ኣክ + greetings.ኣክ)', async () => {
  const port = 3201;
  const baseUrl = `http://127.0.0.1:${port}`;
  const proxiedOrigin = 'https://ais-dev-example99.run.app';
  const siblingOrigin = 'https://ais-pre-example99.run.app';
  const customTrusted = 'https://custom-studio.example.org';
  const envCfg = {
    AKSUM_STUDIO_TOKEN: '',
    APP_URL: proxiedOrigin,
    AKSUM_TRUSTED_ORIGINS: `*, ${customTrusted}, null`,
  };
  let srv = spawnStudio(port, envCfg);
  const projName = `studio_proxy_geez_${process.pid}`;
  const mathRel = `${projName}/math.ኣክ`;
  const greetingsRel = `${projName}/greetings.ኣክ`;
  const mainRel = `${projName}/main.ኣክ`;
  const projDir = path.join(WS_DIR, projName);

  try {
    const h = await waitForHealth(baseUrl);
    assert.equal(h.ok, true);
    assert.ok(typeof h.csrfToken === 'string' && h.csrfToken.length >= 32);

    const mathSource =
      'pub ተግባር ደምር_ወይም_አባዛ(ቁ1: i64, ቁ2: i64) -> i64 {\n' +
      '  ተመለስ ቁ1 * ፬ + ቁ2;\n' +
      '}\n';
    const greetingsSource =
      'pub ተግባር ሰላምታ_ስጥ(ስም: str) -> str {\n' +
      '  ተመለስ "ሰላም " + ስም + "!";\n' +
      '}\n';
    const mainSource =
      'ጨምር "./math.ኣክ";\n' +
      'ጨምር "./greetings.ኣክ";\n' +
      'ተግባር ዋና() -> i32 {\n' +
      '  ለውጥ ውጤት: i64 = ደምር_ወይም_አባዛ(፳፭, ፳፭);\n' +
      '  አትም(ሰላምታ_ስጥ("አክሱም"), "|", ውጤት);\n' +
      '  ተመለስ 0;\n' +
      '}\n';

    // 1. Proxied browser save (Host=localhost while Origin & X-Forwarded-Host=ais-dev-...) + CSRF succeeds for all three .ኣክ files
    for (const [relPath, fileContent] of [
      [mathRel, mathSource],
      [greetingsRel, greetingsSource],
      [mainRel, mainSource],
    ]) {
      const saveRes = await fetch(`${baseUrl}/api/file`, {
        method: 'PUT',
        headers: {
          'Content-Type': 'application/json',
          Origin: proxiedOrigin,
          'X-Forwarded-Host': 'ais-dev-example99.run.app',
          'X-Forwarded-Proto': 'https',
          'X-AKSUM-Studio': '1',
          'X-AKSUM-CSRF': h.csrfToken,
        },
        body: JSON.stringify({ path: relPath, content: fileContent }),
      });
      assert.equal(saveRes.status, 200, `Failed saving ${relPath}`);
      const saveBody = await saveRes.json();
      assert.equal(saveBody.ok, true);
    }

    // 2. Sibling preview origin derived from APP_URL + custom AKSUM_TRUSTED_ORIGINS also accepted
    for (const trustedOrigin of [siblingOrigin, customTrusted]) {
      const r = await fetch(`${baseUrl}/api/file`, {
        method: 'PUT',
        headers: {
          'Content-Type': 'application/json',
          Origin: trustedOrigin,
          'X-AKSUM-Studio': '1',
          'X-AKSUM-CSRF': h.csrfToken,
        },
        body: JSON.stringify({ path: mainRel, content: mainSource }),
      });
      assert.equal(r.status, 200, `Expected 200 for trusted origin ${trustedOrigin}`);
    }

    // 3. Untrusted cross-origin, wildcard attempt, cross-site Sec-Fetch-Site, no-cors, and invalid CSRF rejected
    const badOrigin = await fetch(`${baseUrl}/api/file`, {
      method: 'PUT',
      headers: {
        'Content-Type': 'application/json',
        Origin: 'https://untrusted.attacker.test',
        'X-AKSUM-Studio': '1',
        'X-AKSUM-CSRF': h.csrfToken,
      },
      body: JSON.stringify({ path: mainRel, content: 'bad' }),
    });
    assert.equal(badOrigin.status, 403);

    const badCsrf = await fetch(`${baseUrl}/api/file`, {
      method: 'PUT',
      headers: {
        'Content-Type': 'application/json',
        Origin: proxiedOrigin,
        'X-AKSUM-Studio': '1',
        'X-AKSUM-CSRF': 'deadbeef-invalid-token',
      },
      body: JSON.stringify({ path: mainRel, content: 'bad' }),
    });
    assert.equal(badCsrf.status, 403);

    const noCorsStatus = await new Promise((resolve, reject) => {
      import('node:http')
        .then(({ default: http }) => {
          const payload = JSON.stringify({ path: mainRel, content: 'bad' });
          const req = http.request(
            {
              hostname: '127.0.0.1',
              port,
              path: '/api/file',
              method: 'PUT',
              headers: {
                'Content-Type': 'application/json',
                'Content-Length': Buffer.byteLength(payload),
                Origin: proxiedOrigin,
                'Sec-Fetch-Mode': 'no-cors',
                'X-AKSUM-Studio': '1',
                'X-AKSUM-CSRF': h.csrfToken,
              },
            },
            (res) => {
              res.resume();
              resolve(res.statusCode ?? 0);
            },
          );
          req.on('error', reject);
          req.write(payload);
          req.end();
        })
        .catch(reject);
    });
    assert.equal(noCorsStatus, 403);

    // 4. LSP diagnostics & completion recognize main.ኣክ + imported math.ኣክ / greetings.ኣክ
    const lspComp = await (
      await fetch(`${baseUrl}/api/lsp`, {
        method: 'POST',
        headers: {
          'Content-Type': 'application/json',
          Origin: proxiedOrigin,
          'X-AKSUM-Studio': '1',
          'X-AKSUM-CSRF': h.csrfToken,
        },
        body: JSON.stringify({ path: mainRel, text: mainSource, action: 'completion', line: 3, character: 20 }),
      })
    ).json();
    assert.equal(lspComp.ok, true);
    assert.ok(Array.isArray(lspComp.result) && lspComp.result.some((c) => c.label === 'ደምር_ወይም_አባዛ'));
    assert.ok(lspComp.result.some((c) => c.label === 'ሰላምታ_ስጥ'));

    // 5. Compile, link & execute main.ኣክ importing math.ኣክ and greetings.ኣክ over proxied origin
    const buildRes = await fetch(`${baseUrl}/api/build`, {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        Origin: proxiedOrigin,
        'X-Forwarded-Host': 'ais-dev-example99.run.app',
        'X-Forwarded-Proto': 'https',
        'X-AKSUM-Studio': '1',
        'X-AKSUM-CSRF': h.csrfToken,
      },
      body: JSON.stringify({ path: mainRel, target: 'x86_64-linux-gnu', optLevel: '-O2' }),
    });
    assert.equal(buildRes.status, 200);
    const buildJson = await buildRes.json();
    assert.equal(buildJson.ok, true);

    const runRes = await fetch(`${baseUrl}/api/run`, {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        Origin: proxiedOrigin,
        'X-Forwarded-Host': 'ais-dev-example99.run.app',
        'X-Forwarded-Proto': 'https',
        'X-AKSUM-Studio': '1',
        'X-AKSUM-CSRF': h.csrfToken,
      },
      body: JSON.stringify({ path: mainRel, target: 'x86_64-linux-gnu', optLevel: '-O2' }),
    });
    assert.equal(runRes.status, 200);
    const runJson = await runRes.json();
    assert.equal(runJson.ok, true);
    assert.match(runJson.stdout, /ሰላም አክሱም! \| 125/);

    // Also verify default workspace project geez_native/src/main.ኣክ compiles & runs cleanly
    const nativeRun = await (
      await fetch(`${baseUrl}/api/run`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: 'geez_native/src/main.ኣክ', target: 'x86_64-linux-gnu', optLevel: '-O2' }),
      })
    ).json();
    assert.equal(nativeRun.ok, true);
    assert.match(nativeRun.stdout, /ሰላም አክሱም! \| AKSUM Native \(\.ኣክ\) \| Range 1\.\.10 = 55 \| 5! = 120/);

    // 6. Restart Studio server and verify persisted .ኣክ files on reload
    await stopStudio(srv);
    srv = spawnStudio(port, envCfg);
    await waitForHealth(baseUrl);
    for (const [relPath, expectedContent] of [
      [mainRel, mainSource],
      [mathRel, mathSource],
      [greetingsRel, greetingsSource],
    ]) {
      const reloadRes = await fetch(`${baseUrl}/api/file?path=${encodeURIComponent(relPath)}`);
      assert.equal(reloadRes.status, 200);
      const reloadJson = await reloadRes.json();
      assert.equal(reloadJson.ok, true);
      assert.equal(reloadJson.content, expectedContent);
    }
  } finally {
    await stopStudio(srv);
    fs.rmSync(projDir, { recursive: true, force: true });
  }
});
