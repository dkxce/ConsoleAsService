using System;
using System.IO;

namespace ConsoleAsService
{
    public enum ExeArchitecture
    {
        Unknown,
        NotAnExecutable, // Не валидный exe-файл
        Dos16Bit,        // Старый 16-битный DOS или Windows 3.x (NE/LE)
        X86,             // 32-битный (Native или .NET x86)
        X64,             // 64-битный (Native или .NET x64)
        AnyCpu,          // .NET AnyCPU (запустится как x64 на 64-битной ОС)
        AnyCpuPrefer32,  // .NET AnyCPU с приоритетом 32-бит (запустится как x86)
        Arm32,           // ARM 32-бит
        Arm64            // ARM 64-бит
    }

    public static class UniversalExeDetector
    {
        public static ExeArchitecture Detect(string filePath)
        {
            if (!File.Exists(filePath))
                throw new FileNotFoundException("Файл не найден", filePath);

            using (FileStream fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                using (BinaryReader br = new BinaryReader(fs))
                {

                    // 1. Проверяем минимальный размер DOS-заголовка и сигнатуру "MZ" (0x5A4D)
                    if (fs.Length < 64 || br.ReadUInt16() != 0x5A4D)
                        return ExeArchitecture.NotAnExecutable;

                    // 2. Читаем смещение до заголовка PE (находится по адресу 0x3C)
                    fs.Position = 0x3C;
                    uint peOffset = br.ReadUInt32();

                    // Если смещение выходит за пределы файла — это чистый 16-битный MS-DOS exe
                    if (peOffset == 0 || peOffset + 24 > fs.Length)
                        return ExeArchitecture.Dos16Bit;

                    // 3. Проверяем сигнатуру заголовка ("PE\0\0" = 0x00004550)
                    fs.Position = peOffset;
                    uint peSignature = br.ReadUInt32();

                    if (peSignature != 0x00004550)
                    {
                        // Могут быть старые форматы NE (0x454E) или LE (0x454C) для Win 3.x / OS/2
                        ushort altSig = (ushort)(peSignature & 0xFFFF);
                        if (altSig == 0x454E || altSig == 0x454C)
                            return ExeArchitecture.Dos16Bit;

                        return ExeArchitecture.Unknown;
                    }

                    // 4. Читаем COFF File Header -> поле Machine (2 байта сразу после PE\0\0)
                    ushort machine = br.ReadUInt16();

                    // Пропускаем оставшиеся 18 байт COFF-заголовка, чтобы попасть в Optional Header
                    fs.Position += 18;

                    if (fs.Position + 2 > fs.Length)
                        return ExeArchitecture.Unknown;

                    // 5. Читаем Magic из Optional Header:
                    // 0x010B = PE32 (32-бит)
                    // 0x020B = PE32+ (64-бит)
                    ushort magic = br.ReadUInt16();

                    // Проверяем явные 64-битные архитектуры
                    if (machine == 0x8664 || magic == 0x020B) // IMAGE_FILE_MACHINE_AMD64
                        return ExeArchitecture.X64;

                    if (machine == 0xAA64) // IMAGE_FILE_MACHINE_ARM64
                        return ExeArchitecture.Arm64;

                    if (machine == 0x01C0 || machine == 0x01C4) // ARM / ARMv7
                        return ExeArchitecture.Arm32;

                    // 6. Если это x86 (0x014C), проверяем, не .NET AnyCPU ли это
                    if (machine == 0x014C && magic == 0x010B)
                    {
                        return CheckDotNetFlags(fs, br, peOffset);
                    };

                    return ExeArchitecture.Unknown;
            };
        }

        private static ExeArchitecture CheckDotNetFlags(FileStream fs, BinaryReader br, uint peOffset)
        {
            // В PE32 15-я директория данных (CLR Runtime Header) находится по смещению +208 от Optional Header
            // Optional Header начинается по смещению peOffset + 24. Итого: peOffset + 24 + 208 = peOffset + 232
            long clrDirOffset = peOffset + 232;
            if (clrDirOffset + 8 > fs.Length)
                return ExeArchitecture.X86;

            fs.Position = clrDirOffset;
            uint clrRva = br.ReadUInt32();
            uint clrSize = br.ReadUInt32();

            // Если RVA заголовка CLR равен 0 — это обычный нативный (не .NET) x86 файл
            if (clrRva == 0 || clrSize == 0)
                return ExeArchitecture.X86;

            // Чтобы прочитать флаги CLR, нужно перевести виртуальный адрес (RVA) в физическое смещение в файле
            uint clrFileOffset = RvaToFileOffset(fs, br, peOffset, clrRva);
            if (clrFileOffset == 0 || clrFileOffset + 20 > fs.Length)
                return ExeArchitecture.X86;

            // В структуре IMAGE_COR20_HEADER поле Flags (4 байта) находится по смещению +16
            fs.Position = clrFileOffset + 16;
            uint corFlags = br.ReadUInt32();

            const uint COMIMAGE_FLAGS_32BITREQUIRED = 0x00000002;
            const uint COMIMAGE_FLAGS_32BITPREFERRED = 0x00020000;

            if ((corFlags & COMIMAGE_FLAGS_32BITPREFERRED) != 0)
                return ExeArchitecture.AnyCpuPrefer32;

            if ((corFlags & COMIMAGE_FLAGS_32BITREQUIRED) != 0)
                return ExeArchitecture.X86;

            // Если ни один из 32-битных флагов не стоит — это чистый AnyCPU
            return ExeArchitecture.AnyCpu;
        }

        private static uint RvaToFileOffset(FileStream fs, BinaryReader br, uint peOffset, uint rva)
        {
            fs.Position = peOffset + 6;
            ushort numberOfSections = br.ReadUInt16();

            fs.Position = peOffset + 20;
            ushort sizeOfOptionalHeader = br.ReadUInt16();

            // Таблица секций идет сразу после Optional Header
            long sectionTableOffset = peOffset + 24 + sizeOfOptionalHeader;

            for (int i = 0; i < numberOfSections; i++)
            {
                long currentSection = sectionTableOffset + (i * 40);
                if (currentSection + 40 > fs.Length)
                    break;

                fs.Position = currentSection + 8;
                uint virtualSize = br.ReadUInt32();
                uint virtualAddress = br.ReadUInt32();
                uint sizeOfRawData = br.ReadUInt32();
                uint pointerToRawData = br.ReadUInt32();

                uint sectionSize = Math.Max(virtualSize, sizeOfRawData);
                if (rva >= virtualAddress && rva < virtualAddress + sectionSize)
                {
                    return (rva - virtualAddress) + pointerToRawData;
                }
            }

            return 0;
        }
    }

}

/* SAMPLE
 
ExeArchitecture arch = UniversalExeDetector.Detect(@"C:\Windows\notepad.exe");

switch (arch)
{
    case ExeArchitecture.X64:
    case ExeArchitecture.AnyCpu:
        Console.WriteLine("Запустится как 64-битный процесс (x64)");
        break;
    case ExeArchitecture.X86:
    case ExeArchitecture.AnyCpuPrefer32:
        Console.WriteLine("Запустится как 32-битный процесс (x86)");
        break;
    default:
        Console.WriteLine($"Результат: {arch}");
        break;
}

*/