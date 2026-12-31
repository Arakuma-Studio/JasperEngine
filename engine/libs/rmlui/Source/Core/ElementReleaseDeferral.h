#pragma once

#include "../../Include/RmlUi/Core/Traits.h"
#include "../../Include/RmlUi/Core/Types.h"
#include <cstdint>

namespace Rml {

class Context;
class Element;

/**
    Fork (FX-REMOVE): while one is alive for a context, an element that left this context meanwhile and is released (its last
    ElementPtr is gone) stays in memory, detached, and is destroyed with the outermost deferral of the context. For code that
    goes on with raw element pointers after it has sent events.

    Of one context only: a listener may destroy another context, whose elements must go before its render manager.
    Main thread only, as every Rml element: the background jobs (document compile, glyphs) create and release none.
 */
class ElementReleaseDeferral : NonCopyMoveable {
public:
	/// @param[in] context The context the elements are in, null for none (nothing is deferred then).
	explicit ElementReleaseDeferral(Context* context);
	~ElementReleaseDeferral();

	/// The id of the context's outermost deferral, for the elements that leave the context now; 0 when none is alive.
	static uint32_t GetActiveId(const Context* context);

	/// Keeps the element for later if the deferral with this id is alive.
	/// @return False when it is not: the caller releases the element now.
	static bool Defer(Element* element, uint32_t id);

	/// Destroys what the context's deferral keeps and ends it: the context goes.
	static void ReleaseAll(const Context* context);

	/// True when the element, or an ancestor it went with, is released and only kept by a deferral.
	static bool IsReleased(const Element* element);

private:
	Context* context;
	uint32_t id = 0; // 0: not the outermost one
	Vector<ElementPtr> elements;
};

} // namespace Rml
