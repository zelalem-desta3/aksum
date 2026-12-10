import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { compileAndRun } from '../src-web/compiler/index.ts';
import { SAMPLE_PROGRAMS } from '../src-web/compiler/samples.ts';

const AKSUM_BIN = path.resolve('c-compiler/build/aksum');

function runNative(source: string): {
  success: boolean;
  exitCode: number;
  stdout: string[];
  stderr: string;
} {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'aksum-conf-'));
  const file = path.join(dir, 'prog.ak');
  fs.writeFileSync(file, source, 'utf8');
  try {
    const out = execFileSync(AKSUM_BIN, ['run', file], {
      encoding: 'utf8',
      stdio: ['ignore', 'pipe', 'pipe'],
    });
    const lines = out.length > 0 ? out.replace(/\n$/, '').split('\n') : [];
    return { success: true, exitCode: 0, stdout: lines, stderr: '' };
  } catch (err: unknown) {
    const e = err as { status?: number; stdout?: string; stderr?: string };
    const outStr = e.stdout ?? '';
    const errStr = e.stderr ?? '';
    const lines = outStr.length > 0 ? outStr.replace(/\n$/, '').split('\n') : [];
    // If stderr is empty and exit status is a program return code (e.g. 21, 42, 55, 100, 125)
    const compiledOk = errStr.length === 0;
    return {
      success: compiledOk,
      exitCode: e.status ?? 1,
      stdout: lines,
      stderr: errStr,
    };
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
}

test('Conformance: all web workbench samples produce identical stdout and exit codes on web & native', () => {
  assert.ok(fs.existsSync(AKSUM_BIN), `Native binary missing at ${AKSUM_BIN}`);

  for (const sample of SAMPLE_PROGRAMS) {
    const web = compileAndRun(sample.code, 'x86_64', {
      constantFolding: true,
      deadCodeElimination: true,
    });
    const nat = runNative(sample.code);

    assert.equal(web.success, true, `Web failed for ${sample.id}`);
    assert.equal(nat.success, true, `Native failed for ${sample.id}: ${nat.stderr}`);
    assert.equal(
      nat.exitCode,
      (web.exitCode ?? 0) & 0xff,
      `Exit code mismatch for ${sample.id}`,
    );
    assert.deepEqual(nat.stdout, web.stdout, `Stdout mismatch for ${sample.id}`);
  }
});

test('Conformance: shared valid programs (recursion, defer, switch, structs, strings, Ge\'ez numerals) match web & native', () => {
  const cases: { name: string; code: string }[] = [
    {
      name: 'structs-arrays-defer-switch-loops',
      code: `
        መረጃ ቀለም { ቀይ, አረንጓዴ, ሰማያዊ }
        መዋቅር ሳጥን { ስፋት: ኢ32, ቁመት: ኢ32 }

        ተግባር ዋና(): ኢ32 {
          አስተናግድ አትም("defer-1")
          አስተናግድ አትም("defer-2")
          ለውጥ ሳ = ሳጥን { ስፋት: 3, ቁመት: 4 }
          ሳ.ስፋት = 5
          ለውጥ ድርድር = [10, 20, 30]
          ድርድር[1] += 5
          ለውጥ ድምር = ሳ.ስፋት * ሳ.ቁመት + ቀለም.ሰማያዊ
          ለ (ለውጥ i = 0; i < ርዝመት(ድርድር); i += 1) {
            ድምር += ድርድር[i]
          }
          ለ x ውስጥ 1..=3 {
            ድምር += x
          }
          ወደ (1 << 2) {
            ጉዳይ 4:
              ድምር += (7 & 3)
            ነባሪ:
              ድምር = 0
          }
          ተመለስ ድምር
        }
      `,
    },
    {
      name: 'geez-numerals-strings-floats',
      code: `
        ተግባር ዋና(): ኢ32 {
          ለውጥ s = "አክሱም"
          ለውጥ x = ፪፻፴፬
          አትም(s, ርዝመት(s), s[1], ወደ_ግዕዝ_ቁጥር(x), 1.5 + 2.25)
          ተመለስ x % 100
        }
      `,
    },
  ];

  for (const c of cases) {
    const web = compileAndRun(c.code, 'x86_64', {
      constantFolding: true,
      deadCodeElimination: true,
    });
    const nat = runNative(c.code);
    assert.equal(web.success, true, `Web failed on ${c.name}`);
    assert.equal(nat.success, true, `Native failed on ${c.name}: ${nat.stderr}`);
    assert.equal(nat.exitCode, (web.exitCode ?? 0) & 0xff, `Exit code mismatch on ${c.name}`);
    assert.deepEqual(nat.stdout, web.stdout, `Stdout mismatch on ${c.name}`);
  }
});

test('Conformance: invalid programs fail cleanly on both web and native compilers', () => {
  const invalidPrograms = [
    'ተግባር ዋና(): ኢ32 { ቋሚ x = 1 x = 2 ተመለስ x }',
    'ተግባር ዋና(): ኢ32 { ተመለስ undeclared_ident }',
    'ተግባር ዋና(): ኢ32 { ሰብስብ ተመለስ 0 }',
    'ተግባር ዋና(): ኢ32 { ለውጥ x = "unterminated }',
  ];

  for (const code of invalidPrograms) {
    const web = compileAndRun(code, 'x86_64', {
      constantFolding: true,
      deadCodeElimination: true,
    });
    const nat = runNative(code);
    assert.equal(web.success, false);
    assert.equal(nat.success, false);
  }
});
