// What the instrument tests call of the firmware's own allocator (memory/), which they don't build: the parameter
// tests' allocator stands in for it (../parameters/mocks/memory.cpp), without its fast paths, stack check or the
// queues of memory it can steal back. Each function has the firmware's signature; those not answered as the firmware
// would answer fail the test which calls them (unbuilt.h).
#include "memory/general_memory_allocator.h"
#include "unbuilt.h"

// NOLINTBEGIN(readability-convert-member-functions-to-static)
// The allocator's C-style entries, which e.g. a menu's working copies take memory from, go to the stand-in as the
// firmware's go to its allocator (memory/memory_allocator_interface.cpp).
void* allocLowSpeed(uint32_t requiredSize, void* thingNotToStealFrom) {
	return GeneralMemoryAllocator::get().allocLowSpeed(requiredSize, thingNotToStealFrom);
}
void* allocMaxSpeed(uint32_t requiredSize, void* thingNotToStealFrom) {
	return GeneralMemoryAllocator::get().allocMaxSpeed(requiredSize, thingNotToStealFrom);
}
void GeneralMemoryAllocator::checkStack(char const* /*caller*/) {
	unbuiltFirmware();
}
// The firmware's String, its menus' names among them, frees what it took from allocExternal(), which the stand-in's
// allocations are.
void GeneralMemoryAllocator::deallocExternal(void* address) {
	dealloc(address);
}
void GeneralMemoryAllocator::putStealableInQueue(Stealable* /*stealable*/, StealableQueue /*q*/) {
	unbuiltFirmware();
}
void GeneralMemoryAllocator::putStealableInAppropriateQueue(Stealable* /*stealable*/) {
	unbuiltFirmware();
}
// NOLINTEND(readability-convert-member-functions-to-static)
