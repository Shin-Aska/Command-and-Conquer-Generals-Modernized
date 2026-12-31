// Native sorted-billboard policy. Backend identity and user options remain separate.
#pragma once
namespace RenderParticles {
void AllowEnhancements(bool allowed); // Classic keeps the original hard/plain picture
void SetSoftParticles(bool enabled);
void SetFireLook(bool enabled);
void TakeSceneDepth(); // only a real billboard batch requests the independent main depth

#if defined(ZH_RENDERER_SDL_GPU)
// The sorter has already compared the complete run states and written one immutable
// pair of buffers. Class numbers are meaningful only until this batch ends.
struct SortedBatch {
	static constexpr unsigned Uncached = ~0u;
	inline static thread_local SortedBatch *Current = nullptr;
	const unsigned vertices, indices;
	unsigned first = 0, state = Uncached;
	bool fresh = true;

	SortedBatch(unsigned vertexCount, unsigned indexCount, bool enabled)
		: vertices(vertexCount), indices(indexCount), previous(Current)
	{
		Current = enabled && !previous ? this : nullptr;
	}
	~SortedBatch() {
		Current = previous;
		if (previous) previous->fresh = true;
	}
	SortedBatch(const SortedBatch &) = delete;
	SortedBatch &operator=(const SortedBatch &) = delete;
private:
	SortedBatch *previous;
};
#endif
}
