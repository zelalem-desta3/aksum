import test from 'node:test';
import assert from 'node:assert/strict';
import { compileAndRun } from '../src-web/compiler/index.ts';
import { tokenize, parseEthiopicNumeral } from '../src-web/compiler/lexer.ts';
import { SAMPLE_PROGRAMS } from '../src-web/compiler/samples.ts';
import { TokenType } from '../src-web/compiler/types.ts';

test('Unicode & Ge\'ez Lexer: keywords, Ethiopic numerals, punctuation, and combining marks', () => {
  const src = 'ተግባር ዋና()፡ ኢ32 { ለውጥ ሀ = ፳፭። ተመለስ ሀ }';
  const { tokens, diagnostics } = tokenize(src);
  assert.equal(diagnostics.length, 0);
  assert.equal(tokens[0].type, TokenType.KW_FUNC);
  assert.equal(tokens[0].isGeezKeyword, true);
  assert.equal(tokens[1].lexeme, 'ዋና');
  assert.equal(tokens[1].column, 6); // 5 chars + 1 space = col 6 (codepoint/column accurate)
  const numTok = tokens.find((t) => t.lexeme === '፳፭');
  assert.ok(numTok);
  assert.equal(numTok.type, TokenType.INTEGER);
  assert.equal(numTok.intValue, 25);

  assert.equal(parseEthiopicNumeral('፩'), 1);
  assert.equal(parseEthiopicNumeral('፲'), 10);
  assert.equal(parseEthiopicNumeral('፻'), 100);
  assert.equal(parseEthiopicNumeral('፪፻፴፬'), 234);
  assert.equal(parseEthiopicNumeral('፼'), 10000);
});

test('Unicode Security: rejects invalid UTF-8 replacement & lone surrogates', () => {
  const bad = 'ተግባር ዋና() { \uFFFD \uD800 }';
  const { diagnostics } = tokenize(bad);
  assert.ok(diagnostics.length >= 2);
  assert.ok(diagnostics.every((d) => d.stage === 'lexer' && d.severity === 'error'));
});

test('Unicode Normalization: NFD combining marks normalize cleanly without skewing columns', () => {
  const nfd = 'ለውጥ a\u0301 = 5';
  const { tokens, diagnostics } = tokenize(nfd);
  assert.equal(diagnostics.length, 0);
  assert.equal(tokens[1].lexeme, 'á');
});

test('Original Repository Samples: geez.አክ, hello.አክ, test.አክ, simple.አክ, program.አክ', () => {
  const expected: Record<string, { exitCode: number; stdout: string[] }> = {
    geez: { exitCode: 0, stdout: [] },
    hello: { exitCode: 0, stdout: ['Hello World!'] },
    test: { exitCode: 125, stdout: [] },
    simple: { exitCode: 42, stdout: [] },
    program: { exitCode: 100, stdout: [] },
    fibonacci: { exitCode: 21, stdout: ['Fibonacci(8) = 21'] },
    'geez-structs-arrays': {
      exitCode: 55,
      stdout: [
        'አራት አባላት ተገኝተዋል፣ ጠቅላላ = 55',
        'ተግባር ዋና ተጠናቋል (deferred cleanup)',
      ],
    },
  };

  for (const sample of SAMPLE_PROGRAMS) {
    const res = compileAndRun(sample.code, 'x86_64', {
      constantFolding: true,
      deadCodeElimination: true,
    });
    assert.equal(res.success, true, `Sample ${sample.id} failed: ${JSON.stringify(res.diagnostics)}`);
    const exp = expected[sample.id];
    if (exp) {
      assert.equal(res.exitCode, exp.exitCode, `Exit code mismatch for ${sample.id}`);
      assert.deepEqual(res.stdout, exp.stdout, `Stdout mismatch for ${sample.id}`);
    }
  }
});

test('Language Features: for/ለ loops, ranges, switch/ወደ, structs, enums, arrays, defer, bitwise', () => {
  const code = `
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
  `;

  const res = compileAndRun(code, 'x86_64', {
    constantFolding: true,
    deadCodeElimination: true,
  });
  assert.equal(res.success, true, JSON.stringify(res.diagnostics));
  // 5*4 + 2 = 22; + (10+25+30=65) = 87; + (1+2+3=6) = 93; + (7&3=3) = 96
  assert.equal(res.exitCode, 96);
  // LIFO defer order
  assert.deepEqual(res.stdout, ['defer-2', 'defer-1']);
});

test('Semantic Validation: catches undeclared vars, const reassignment, redeclaration, break outside loop', () => {
  const badCode = `
    ተግባር ዋና(): ኢ32 {
      ቋሚ x = 10
      x = 20
      ለውጥ x = 30
      ሰብስብ
      ተመለስ unknown_var
    }
  `;
  const res = compileAndRun(badCode, 'x86_64', {
    constantFolding: true,
    deadCodeElimination: true,
  });
  assert.equal(res.success, false);
  assert.ok(res.diagnostics.length >= 4);
});

test('IR Optimizer & Multi-Target Codegen: folds constants and emits x86_64, arm64, riscv64', () => {
  const code = `
    func main(): int {
      print("Aksum")
      return 150 - 25;
    }
  `;
  const x86 = compileAndRun(code, 'x86_64', {
    constantFolding: true,
    deadCodeElimination: true,
  });
  assert.ok(x86.optimizedIrText.includes('ተመለስ 125'));
  assert.ok(x86.assembly.includes('.section .rodata'));
  assert.ok(x86.assembly.includes('.asciz "Aksum"'));
  assert.ok(x86.assembly.includes('movq    $125, %rax'));

  const arm = compileAndRun(code, 'arm64', {
    constantFolding: true,
    deadCodeElimination: true,
  });
  assert.ok(arm.assembly.includes('bl      _aksum_println'));
  assert.ok(arm.assembly.includes('mov     x0, #125'));

  const riscv = compileAndRun(code, 'riscv64', {
    constantFolding: true,
    deadCodeElimination: true,
  });
  assert.ok(riscv.assembly.includes('call    aksum_println'));
  assert.ok(riscv.assembly.includes('li      a0, 125'));
});

test('Runtime Safety: division by zero and infinite loop step guard', () => {
  const divZero = compileAndRun('ተግባር ዋና(): ኢ32 { ተመለስ 10 / 0 }', 'x86_64', {
    constantFolding: false,
    deadCodeElimination: false,
  });
  assert.equal(divZero.success, false);
  assert.ok(divZero.diagnostics.some((d) => d.stage === 'runtime'));

  const infLoop = compileAndRun('ተግባር ዋና(): ኢ32 { እስከ እውነት { } ተመለስ 0 }', 'x86_64', {
    constantFolding: false,
    deadCodeElimination: false,
  });
  assert.equal(infLoop.success, false);
  assert.ok(infLoop.diagnostics.some((d) => d.stage === 'runtime'));
});
