#pragma once
// What RmlUi needs from Lumen besides drawing and fonts: the clock and log (lm_platform.h), files read from Lumen's
// folder, and images decoded for the renderers.

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/SystemInterface.h>

#include <functional>
#include <vector>

namespace lumen {

class UiSystem final : public Rml::SystemInterface {
public:
	double GetElapsedTime() override;
	bool LogMessage(Rml::Log::Type type, const Rml::String& message) override;
	// Absolute paths ("hdd:\\Games\\...", "/home/...") are kept as they are, so images can come from game folders;
	// RmlUi's own join would make a leading slash relative to Lumen's folder.
	void JoinPath(Rml::String& translated_path, const Rml::String& document_path, const Rml::String& path) override;
};

// Relative paths are taken from base, Lumen's folder (game:\ on the console); RmlUi joins them with '/', which xsdk's
// files take as well as '\'. Paths starting "lumen:" aren't files: their bytes come from the memory source.
class UiFiles final : public Rml::FileInterface {
public:
	// Fills data with the bytes a "lumen:" path names; false when there are none.
	using MemorySource = std::function<bool(const Rml::String& path, std::vector<unsigned char>& data)>;

	explicit UiFiles(Rml::String base);
	void SetMemorySource(MemorySource source);
	Rml::FileHandle Open(const Rml::String& path) override;
	void Close(Rml::FileHandle file) override;
	size_t Read(void* buffer, size_t size, Rml::FileHandle file) override;
	bool Seek(Rml::FileHandle file, long offset, int origin) override;
	size_t Tell(Rml::FileHandle file) override;
	size_t Length(Rml::FileHandle file) override;

private:
	Rml::String base;
	MemorySource memory;
};

// A PNG, JPEG, TGA or BMP file through RmlUi's file interface, as RGBA bytes with premultiplied alpha, as RmlUi's
// renderers take them; false when it can't be read or decoded.
bool ui_load_image(const Rml::String& path, std::vector<Rml::byte>& pixels, Rml::Vector2i& size);

// Whether a path names a drive ("hdd:") or starts with a slash, rather than being under Lumen's folder.
bool ui_path_absolute(const Rml::String& path);

} // namespace lumen
