#include "core/file.hpp"
#include "core/log.hpp"
#include "renderer/shader_source.hpp"

#include <windows.h>
#include <d3dcompiler.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>

// Compiles shaders at build time so the engine never compiles HLSL. Stops with exit code 1 and
// the compiler's errors (file and line) if a shader doesn't compile.
//
//   compile_shaders engine <out.hpp>
//       The engine's vertex shader and default pixel shader, as C++ arrays for the renderer.
//   compile_shaders pixel <in.hlsl> <out.cso>
//       One pixel shader: the engine header, the file, the engine footer.

constexpr int ENGINE_ARGUMENT_COUNT = 3;
constexpr int PIXEL_ARGUMENT_COUNT = 4;
constexpr uint32_t BYTES_PER_LINE = 16;
constexpr UINT COMPILE_FLAGS = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3 |
                               D3DCOMPILE_WARNINGS_ARE_ERRORS;

// Errors in the engine's header and footer are reported under this name, not the shader's.
constexpr const char* HEADER_LINE_DIRECTIVE = "#line 1 \"pizzabox shader header\"\n";

static bool compile(const std::string& source,
                    const char* name,
                    const char* entry,
                    const char* target,
                    ID3DBlob** blob);
static std::string pixel_source(const char* name, const char* source, size_t source_length);
static bool read_file(const char* path, std::string* contents);
static bool write_array(FILE* file, const char* array_name, ID3DBlob* blob);
static bool compile_engine(const char* output_path);
static bool compile_pixel(const char* input_path, const char* output_path);

int main(int argc, char** argv)
{
    bool compiled = false;

    if (argc == ENGINE_ARGUMENT_COUNT && strcmp(argv[1], "engine") == 0)
    {
        compiled = compile_engine(argv[2]);
    }
    else if (argc == PIXEL_ARGUMENT_COUNT && strcmp(argv[1], "pixel") == 0)
    {
        compiled = compile_pixel(argv[2], argv[3]);
    }
    else
    {
        log_error("usage: compile_shaders engine <out.hpp> | pixel <in.hlsl> <out.cso>");
    }

    return compiled ? 0 : 1;
}

static bool compile(const std::string& source,
                    const char* name,
                    const char* entry,
                    const char* target,
                    ID3DBlob** blob)
{
    ID3DBlob* errors = nullptr;
    HRESULT result = D3DCompile(source.data(), source.size(), name, nullptr, nullptr, entry,
                                target, COMPILE_FLAGS, 0, blob, &errors);

    if (errors)
    {
        log_error("%s", (const char*)errors->GetBufferPointer());
        errors->Release();
    }

    if (FAILED(result))
    {
        log_error("Shader '%s' (%s) failed to compile", name, target);
        return false;
    }

    return true;
}

// The engine header, then the shader's own source with line numbers counted from its first line
// under its own name, then the engine footer.
static std::string pixel_source(const char* name, const char* source, size_t source_length)
{
    std::string joined = HEADER_LINE_DIRECTIVE;
    joined += SHADER_HEADER;
    joined += "#line 1 \"";
    joined += name;
    joined += "\"\n";
    joined.append(source, source_length);
    joined += SHADER_FOOTER;
    return joined;
}

static bool read_file(const char* path, std::string* contents)
{
    FILE* file = file_open(path, "rb");
    if (!file)
    {
        log_error("Can't open %s", path);
        return false;
    }

    char buffer[BUFSIZ];
    size_t read_count = 0;
    while ((read_count = fread(buffer, 1, sizeof(buffer), file)) > 0)
    {
        contents->append(buffer, read_count);
    }

    bool failed = ferror(file) != 0;
    if (fclose(file) != 0 || failed)
    {
        log_error("Can't read %s", path);
        return false;
    }

    return true;
}

static bool write_array(FILE* file, const char* array_name, ID3DBlob* blob)
{
    const uint8_t* bytes = (const uint8_t*)blob->GetBufferPointer();
    size_t size = blob->GetBufferSize();

    if (fprintf(file, "constexpr uint8_t %s[] = {", array_name) < 0)
    {
        return false;
    }

    for (size_t index = 0; index < size; ++index)
    {
        const char* separator = (index % BYTES_PER_LINE == 0) ? "\n    " : " ";
        if (fprintf(file, "%s0x%02x,", separator, bytes[index]) < 0)
        {
            return false;
        }
    }

    return fprintf(file, "\n};\n\n") >= 0;
}

static bool compile_engine(const char* output_path)
{
    ID3DBlob* vertex = nullptr;
    ID3DBlob* pixel = nullptr;
    std::string default_source = pixel_source("default", SHADER_DEFAULT_PIXEL_SOURCE,
                                              strlen(SHADER_DEFAULT_PIXEL_SOURCE));

    std::string vertex_source = std::string(HEADER_LINE_DIRECTIVE) + SHADER_HEADER;
    bool compiled = compile(vertex_source, "engine vertex shader", SHADER_VERTEX_ENTRY_POINT,
                            SHADER_VERTEX_TARGET, &vertex) &&
                    compile(default_source, "default", SHADER_PIXEL_ENTRY_POINT,
                            SHADER_PIXEL_TARGET, &pixel);

    bool written = false;
    if (compiled)
    {
        FILE* file = file_open(output_path, "wb");
        if (file)
        {
            written = fprintf(file, "#pragma once\n\n// Generated by tools/compile_shaders.cpp "
                                    "from src/renderer/shader_source.hpp. Don't edit.\n\n"
                                    "#include <stdint.h>\n\n") >= 0 &&
                      write_array(file, "RENDERER_VERTEX_SHADER", vertex) &&
                      write_array(file, "RENDERER_DEFAULT_PIXEL_SHADER", pixel);
            written = fclose(file) == 0 && written;
        }

        if (!written)
        {
            log_error("Can't write %s", output_path);
        }
    }

    if (vertex)
    {
        vertex->Release();
    }

    if (pixel)
    {
        pixel->Release();
    }

    if (written)
    {
        log_output("compiled engine shaders into %s", output_path);
    }

    return written;
}

static bool compile_pixel(const char* input_path, const char* output_path)
{
    std::string source;
    if (!read_file(input_path, &source))
    {
        return false;
    }

    ID3DBlob* blob = nullptr;
    std::string joined = pixel_source(input_path, source.data(), source.size());
    if (!compile(joined, input_path, SHADER_PIXEL_ENTRY_POINT, SHADER_PIXEL_TARGET, &blob))
    {
        return false;
    }

    bool written = false;
    FILE* file = file_open(output_path, "wb");
    if (file)
    {
        size_t size = blob->GetBufferSize();
        written = fwrite(blob->GetBufferPointer(), 1, size, file) == size;
        written = fclose(file) == 0 && written;
    }

    blob->Release();

    if (!written)
    {
        log_error("Can't write %s", output_path);
        return false;
    }

    log_output("compiled %s", output_path);
    return true;
}
