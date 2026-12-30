/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sonicmorph {

// Lock-free Single-Producer Single-Consumer ring buffer for float audio samples.
// Zero dynamic allocations; wait-free push (drops excess samples safely when full)
// and wait-free pop. Power-of-2 capacity enables branchless index masking and
// wraparound-safe uint32_t monotonic index arithmetic.
template<size_t Capacity = 4096> class SpscRingBuffer {
	static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0,
		      "SpscRingBuffer Capacity must be a power of 2 >= 2");
	static_assert(Capacity <= (static_cast<size_t>(1u) << 30),
		      "SpscRingBuffer Capacity must fit comfortably within uint32_t arithmetic");

public:
	static constexpr size_t kCapacity = Capacity;
	static constexpr uint32_t kMask = static_cast<uint32_t>(Capacity - 1);

	SpscRingBuffer() = default;
	SpscRingBuffer(const SpscRingBuffer &) = delete;
	SpscRingBuffer &operator=(const SpscRingBuffer &) = delete;
	SpscRingBuffer(SpscRingBuffer &&) = delete;
	SpscRingBuffer &operator=(SpscRingBuffer &&) = delete;

	// Producer-only: pushes up to `count` float samples.
	// If the buffer does not have enough free space, excess samples are dropped safely
	// without blocking. Returns the number of samples actually written.
	size_t push(const float *data, size_t count) noexcept
	{
		if (data == nullptr || count == 0) {
			return 0;
		}

		const uint32_t head = head_.load(std::memory_order_relaxed);
		const uint32_t tail = tail_.load(std::memory_order_acquire);
		const uint32_t used = head - tail;
		const uint32_t cap = static_cast<uint32_t>(Capacity);
		const uint32_t freeSpace = (used >= cap) ? 0u : (cap - used);
		const size_t toWrite = (std::min)(count, static_cast<size_t>(freeSpace));
		if (toWrite == 0) {
			return 0;
		}

		const size_t writePos = static_cast<size_t>(head & kMask);
		const size_t firstPart = (std::min)(toWrite, Capacity - writePos);
		std::memcpy(buffer_.data() + writePos, data, firstPart * sizeof(float));

		const size_t secondPart = toWrite - firstPart;
		if (secondPart > 0) {
			std::memcpy(buffer_.data(), data + firstPart, secondPart * sizeof(float));
		}

		head_.store(head + static_cast<uint32_t>(toWrite), std::memory_order_release);
		return toWrite;
	}

	// Consumer-only: pops up to `maxCount` float samples into `out`.
	// Returns the number of samples actually read.
	size_t pop(float *out, size_t maxCount) noexcept
	{
		if (out == nullptr || maxCount == 0) {
			return 0;
		}

		const uint32_t tail = tail_.load(std::memory_order_relaxed);
		const uint32_t head = head_.load(std::memory_order_acquire);
		const uint32_t avail = head - tail;
		const size_t toRead = (std::min)(maxCount, static_cast<size_t>(avail));
		if (toRead == 0) {
			return 0;
		}

		const size_t readPos = static_cast<size_t>(tail & kMask);
		const size_t firstPart = (std::min)(toRead, Capacity - readPos);
		std::memcpy(out, buffer_.data() + readPos, firstPart * sizeof(float));

		const size_t secondPart = toRead - firstPart;
		if (secondPart > 0) {
			std::memcpy(out + firstPart, buffer_.data(), secondPart * sizeof(float));
		}

		tail_.store(tail + static_cast<uint32_t>(toRead), std::memory_order_release);
		return toRead;
	}

	// Consumer-side clear (safe to call from consumer thread without mutating head_).
	void clear() noexcept
	{
		const uint32_t head = head_.load(std::memory_order_acquire);
		tail_.store(head, std::memory_order_release);
	}

	// Approximate number of samples currently available to read.
	size_t available() const noexcept
	{
		const uint32_t head = head_.load(std::memory_order_acquire);
		const uint32_t tail = tail_.load(std::memory_order_acquire);
		return static_cast<size_t>(head - tail);
	}

	constexpr size_t capacity() const noexcept { return Capacity; }

private:
	// Separating head_ and tail_ across buffer_ avoids false sharing without alignas padding warnings.
	std::atomic<uint32_t> head_{0u};
	std::array<float, Capacity> buffer_{};
	std::atomic<uint32_t> tail_{0u};
};

} // namespace sonicmorph
