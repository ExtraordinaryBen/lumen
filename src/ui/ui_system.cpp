#include "ui_system.h"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Log.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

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

namespace {

// A file read from disk, or one made in memory by the memory source.
struct UiFile {
	FILE* file = nullptr;
	std::vector<unsigned char> data;
	size_t at = 0;
};

UiFile* file_of(Rml::FileHandle handle)
{
	return reinterpret_cast<UiFile*>(handle);
}

} // namespace

UiFiles::UiFiles(Rml::String base) : base(std::move(base)) {}

void UiFiles::SetMemorySource(MemorySource source)
{
	memory = std::move(source);
}

Rml::FileHandle UiFiles::Open(const Rml::String& path)
{
	auto file = std::make_unique<UiFile>();
	if (path.rfind("lumen:", 0) == 0) {
		if (!memory || !memory(path, file->data))
			return 0;
	} else {
		const Rml::String full = ui_path_absolute(path) ? path : base + path;
		file->file = fopen(full.c_str(), "rb");
		if (!file->file)
			return 0;
	}
	return reinterpret_cast<Rml::FileHandle>(file.release());
}

void UiFiles::Close(Rml::FileHandle handle)
{
	UiFile* const file = file_of(handle);
	if (file->file)
		fclose(file->file);
	delete file;
}

size_t UiFiles::Read(void* buffer, size_t size, Rml::FileHandle handle)
{
	UiFile* const file = file_of(handle);
	if (file->file)
		return fread(buffer, 1, size, file->file);
	const size_t take = std::min(size, file->data.size() - std::min(file->at, file->data.size()));
	memcpy(buffer, file->data.data() + file->at, take);
	file->at += take;
	return take;
}

bool UiFiles::Seek(Rml::FileHandle handle, long offset, int origin)
{
	UiFile* const file = file_of(handle);
	if (file->file)
		return fseek(file->file, offset, origin) == 0;
	const long from = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? (long)file->at : (long)file->data.size();
	if (from + offset < 0 || (size_t)(from + offset) > file->data.size())
		return false;
	file->at = (size_t)(from + offset);
	return true;
}

size_t UiFiles::Tell(Rml::FileHandle handle)
{
	UiFile* const file = file_of(handle);
	if (!file->file)
		return file->at;
	const long at = ftell(file->file);
	return at < 0 ? 0 : (size_t)at;
}

size_t UiFiles::Length(Rml::FileHandle handle)
{
	UiFile* const file = file_of(handle);
	if (!file->file)
		return file->data.size();
	FILE* const f = file->file;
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
