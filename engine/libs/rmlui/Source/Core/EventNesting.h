#pragma once

#include "../../Include/RmlUi/Core/ObserverPtr.h"
#include "../../Include/RmlUi/Core/Traits.h"
#include "../../Include/RmlUi/Core/Types.h"

namespace Rml {

class Element;

/**
    Fork (FX-NESTED): one is alive while an event is sent that its own listener can raise again by what it does to the element:
    'change' (the listener sets the value) and 'focus' (it focuses something). A listener that always does recursed until the
    stack ended. At the limit the element's next nested event is refused, and the element gets none until the outermost
    event is done (each event may raise two: one refusal alone would leave 2^limit of them).

    The limit counts all nested events, and refuses only an element that is in the nesting already: a chain through different
    elements ends by itself. It is below the nesting at which Lua gives up ("C stack overflow", 200 C levels, four or more for
    each event), so that C++ and Lua listeners behave the same.

    Main thread only, as every Rml element.
 */
class EventNesting : NonCopyMoveable {
public:
	static constexpr int Limit = 32;

	/// @param[in] event_name For the warning, which each element gives once.
	EventNesting(Element* element, const char* event_name);
	~EventNesting();

	/// The caller does not send the event.
	bool IsRefused() const { return refused; }

private:
	EventNesting* const outer;
	Element* const element;
	const int depth;
	bool refused = false;
	Vector<ObserverPtr<Element>> refused_elements; // used in the outermost one
};

} // namespace Rml
