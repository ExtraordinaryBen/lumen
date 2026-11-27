#include "ui_system.h"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Log.h>

#include <cstdio>

extern "C" {
#include "lm_platform.h"
}

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#include "stb_image.h"

namespace lumen {

double UiSystem::GetElapsedTime()
{
	static const uint64_t start = lm_now_ms();
	return (double)(lm_now_ms() - start) / 1000.0;
}

bool UiSystem::LogMessage(Rml::Log::Type type, const Rml::String& message)
{
	const char* kind = type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT ? "error: "
		: type == Rml::Log::LT_WARNING                                          ? "warning: "
																				: "";
	lm_log("rml: %s%s", kind, message.c_str());
	return true;
}

void UiSystem::JoinPath(Rml::String& translated_path, const Rml::String& document_path, const Rml::String& path)
{
	if (ui_path_absolute(path))
		translated_path = path;
	else
		Rml::SystemInterface::JoinPath(translated_path, document_path, path);
}

bool ui_path_absolute(const Rml::String& path)
{
	// A drive name ("hdd:") or a leading slash.
	return !path.empty() && (path[0] == '/' || path.find(':') != Rml::String::npos);
}

UiFiles::UiFiles(Rml::String base) : base(std::move(base)) {}

Rml::FileHandle UiFiles::Open(const Rml::String& path)
{
	const Rml::String full = ui_path_absolute(path) ? path : base + path;
	return reinterpret_cast<Rml::FileHandle>(fopen(full.c_str(), "rb"));
}

void UiFiles::Close(Rml::FileHandle file)
{
	fclose(reinterpret_cast<FILE*>(file));
}

size_t UiFiles::Read(void* buffer, size_t size, Rml::FileHandle file)
{
	return fread(buffer, 1, size, reinterpret_cast<FILE*>(file));
}

bool UiFiles::Seek(Rml::FileHandle file, long offset, int origin)
{
	return fseek(reinterpret_cast<FILE*>(file), offset, origin) == 0;
}

size_t UiFiles::Tell(Rml::FileHandle file)
{
	const long at = ftell(reinterpret_cast<FILE*>(file));
	return at < 0 ? 0 : (size_t)at;
}

size_t UiFiles::Length(Rml::FileHandle file)
{
	FILE* const f = reinterpret_cast<FILE*>(file);
	const long at = ftell(f);
	fseek(f, 0, SEEK_END);
	const long length = ftell(f);
	fseek(f, at, SEEK_SET);
	return length < 0 ? 0 : (size_t)length;
}

bool ui_load_image(const Rml::String& path, std::vector<Rml::byte>& pixels, Rml::Vector2i& size)
{
	Rml::FileInterface* const files = Rml::GetFileInterface();
	const Rml::FileHandle file = files->Open(path);
	if (!file) {
		Rml::Log::Message(Rml::Log::LT_WARNING, "image %s: can't open it", path.c_str());
		return false;
	}
	std::vector<unsigned char> data(files->Length(file));
	const size_t read = files->Read(data.data(), data.size(), file);
	files->Close(file);
	int width = 0, height = 0, channels = 0;
	unsigned char* rgba =
		read == data.size() ? stbi_load_from_memory(data.data(), (int)data.size(), &width, &height, &channels, 4) : nullptr;
	if (!rgba) {
		Rml::Log::Message(Rml::Log::LT_WARNING, "image %s: can't decode it (%s)", path.c_str(), stbi_failure_reason());
		return false;
	}
	pixels.assign(rgba, rgba + (size_t)width * (size_t)height * 4);
	stbi_image_free(rgba);
	for (size_t i = 0; i < pixels.size(); i += 4) {
		const unsigned a = pixels[i + 3];
		for (size_t c = 0; c < 3; c++)
			pixels[i + c] = (Rml::byte)((pixels[i + c] * a + 127) / 255);
	}
	size = Rml::Vector2i(width, height);
	return true;
}

} // namespace lumen
