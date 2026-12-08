import base64
import os


def generate_cs_class(
    files_to_pack: list[str],
    output_cs_path: str,
    namespace_name: str = "EmbeddedResources",
    class_name: str = "FileStorage",
):
    """Reads the file list, encodes the files to Base64 and generates a C# class

    with the SaveFile(byte[] data, string filename) method.
    """
    properties_code = []
    extract_all_lines = []

    for filepath in files_to_pack:
        if not os.path.isfile(filepath):
            print(f"[!] File not found and will be skipped: {filepath}")
            continue

        filename = os.path.basename(filepath)
        # Build a valid C# property name (for example data.bin -> File_data_bin)
        safe_prop_name = "File_" + "".join(
            c if c.isalnum() else "_" for c in filename
        )

        with open(filepath, "rb") as f:
            b64_data = base64.b64encode(f.read()).decode("utf-8")

        # Generate a property that returns byte[]
        prop = f"""        public static byte[] {safe_prop_name} => Convert.FromBase64String("{b64_data}");"""
        properties_code.append(prop)

        # Add the call to the ExtractAll helper method
        extract_all_lines.append(
            f'            SaveFile({safe_prop_name}, "{filename}");'
        )

    cs_template = f"""using System;
using System.IO;

namespace {namespace_name}
{{
    public static class {class_name}
    {{
        // Embedded binary data
{chr(10).join(properties_code)}

        /// <summary>
        /// Saves a byte array to the specified file (creates directories when needed).
        /// </summary>
        public static void SaveFile(byte[] data, string filename)
        {{
            if (data == null) throw new ArgumentNullException(nameof(data));
            if (string.IsNullOrWhiteSpace(filename)) throw new ArgumentException("File name cannot be empty.", nameof(filename));

            string directory = Path.GetDirectoryName(filename);
            if (!string.IsNullOrEmpty(directory) && !Directory.Exists(directory))
            {{
                Directory.CreateDirectory(directory);
            }}

            File.WriteAllBytes(filename, data);
        }}

        /// <summary>
        /// Optional method: extracts all embedded files into the specified folder.
        /// </summary>
        public static void ExtractAll(string outputDirectory = "")
        {{
            string prevDir = Directory.GetCurrentDirectory();
            try
            {{
                if (!string.IsNullOrEmpty(outputDirectory))
                {{
                    Directory.CreateDirectory(outputDirectory);
                    Directory.SetCurrentDirectory(outputDirectory);
                }}

{chr(10).join(extract_all_lines)}
            }}
            finally
            {{
                Directory.SetCurrentDirectory(prevDir);
            }}
        }}
    }}
}}
"""

    with open(output_cs_path, "w", encoding="utf-8") as out_file:
        out_file.write(cs_template)

    print(f"[+] C# class generated successfully: {output_cs_path}")


if __name__ == "__main__":
    # Example usage:
    # Specify the paths of the files to embed into the C# code
    files = [
        "../bin/Win32/Release/NetHook32.dll", 
        "../bin/Win32/Release/NetHook32Inject.exe",
        "../bin/x64/Release/NetHook64.dll", 
        "../bin/x64/Release/NetHook64Inject.exe"
        ]

    # Create test files for the demo when they are missing
    for f in files:
        if not os.path.exists(f):
            with open(f, "wb") as tmp:
                tmp.write(b"\x00\x01\x02\x03HelloBinaryWorld")

    generate_cs_class(
        files_to_pack=files,
        output_cs_path="../../ConsoleAsService/FileStorage.cs",
        namespace_name="MyApp.Resources",
        class_name="FileStorage",
    )
