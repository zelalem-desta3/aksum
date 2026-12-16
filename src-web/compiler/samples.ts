export interface SampleProgram {
  id: string;
  filename: string;
  title: string;
  subtitle: string;
  code: string;
}

export const SAMPLE_PROGRAMS: SampleProgram[] = [
  {
    id: 'geez',
    filename: 'geez.ኣክ',
    title: "Ge'ez Entry (geez.ኣክ)",
    subtitle: "Original repository Ge'ez script minimal program",
    code: `ተግባር ዋና(): ኢ32 {
    ተመለስ 0
}`,
  },
  {
    id: 'geez-calc',
    filename: 'ሂሳብ.ኣክ',
    title: "Ge'ez Arithmetic & Print",
    subtitle: "Variables, loops, and Ge'ez output with አትም / ለውጥ / እስከ",
    code: `// የአክሱም ቋንቋ ምሳሌ (AKSUM Ge'ez Example)
ተግባር ዋና(): ኢ32 {
    ለውጥ ድምር = 0
    ለውጥ ቆጣሪ = 1

    እስከ ቆጣሪ <= 5 {
        ድምር += ቆጣሪ * 10
        ቆጣሪ += 1
    }

    አትም("ድምር =", ድምር, "| በግዕዝ:", ወደ_ግዕዝ_ቁጥር(ድምር))
    ተመለስ ድምር
}`,
  },
  {
    id: 'geez-structs-arrays',
    filename: 'መዋቅር.ኣክ',
    title: "Structs, Arrays & Defer (መዋቅር.ኣክ)",
    subtitle: 'Demonstrates መዋቅር, ድርድር, ለ..ውስጥ range, ወደ/switch, and አስተናግድ/defer',
    code: `መዋቅር ነጥብ {
    x: ኢ32,
    y: ኢ32
}

ተግባር ዋና(): ኢ32 {
    አስተናግድ አትም("ተግባር ዋና ተጠናቋል (deferred cleanup)")

    ለውጥ ቦታ = ነጥብ { x: ፲, y: ፳፭ }
    ለውጥ ቁጥሮች = [፪, ፬, ፮, ፰]
    ለውጥ ጠቅላላ = ቦታ.x + ቦታ.y

    ለ ቁ ውስጥ ቁጥሮች {
        ጠቅላላ += ቁ
    }

    ወደ len(ቁጥሮች) {
        ጉዳይ 4:
            አትም("አራት አባላት ተገኝተዋል፣ ጠቅላላ =", ጠቅላላ)
        ነባሪ:
            አትም("ሌላ መጠን")
    }

    ተመለስ ጠቅላላ
}`,
  },
  {
    id: 'hello',
    filename: 'hello.ኣክ',
    title: 'Hello World (hello.ኣክ)',
    subtitle: 'Original repository Hello World example',
    code: `func main() {
    print("Hello World!")
    return 0
}`,
  },
  {
    id: 'test',
    filename: 'test.ኣክ',
    title: 'Arithmetic Test (test.ኣክ)',
    subtitle: 'Original repository subtraction codegen test (returns 125)',
    code: `func main(): int {
    return 150 - 25;
}`,
  },
  {
    id: 'simple',
    filename: 'simple.ኣክ',
    title: 'Simple Return (simple.ኣክ)',
    subtitle: 'Original repository return 42 test',
    code: `func main(): int {
    return 42;
}`,
  },
  {
    id: 'program',
    filename: 'program.ኣክ',
    title: 'Program 100 (program.ኣክ)',
    subtitle: 'Original repository return 100 test',
    code: `func main(): int {
    return 100;
}`,
  },
  {
    id: 'fibonacci',
    filename: 'ፊቦናቺ.ኣክ',
    title: 'Recursive Function (ፊቦናቺ.ኣክ)',
    subtitle: "Mixed Ge'ez & recursion with ተግባር / ከሆነ / ሌላ",
    code: `ተግባር ፊቦ(n: ኢ32): ኢ32 {
    ከሆነ n <= 1 {
        ተመለስ n
    } ሌላ {
        ተመለስ ፊቦ(n - 1) + ፊቦ(n - 2)
    }
}

ተግባር ዋና(): ኢ32 {
    ለውጥ ውጤት = ፊቦ(8)
    አትም("Fibonacci(8) =", ውጤት)
    ተመለስ ውጤት
}`,
  },
];
