#include "EventNesting.h"
#include "../../Include/RmlUi/Core/Element.h"
#include "../../Include/RmlUi/Core/Log.h"

namespace Rml {

static EventNesting* innermost = nullptr;

EventNesting::EventNesting(Element* element, const char* event_name) :
	outer(innermost), element(element), depth(outer ? outer->depth + 1 : 1)
{
	innermost = this;
	if (!outer)
		return;

	EventNesting* outermost = outer;
	bool nested = outer->element == element;
	while (outermost->outer)
	{
		outermost = outermost->outer;
		nested = nested || outermost->element == element;
	}

	for (const ObserverPtr<Element>& refused_element : outermost->refused_elements)
		refused = refused || refused_element.get() == element;
	if (refused || !nested || depth <= Limit)
		return;

	refused = true;
	outermost->refused_elements.push_back(element->GetObserverPtr());
	if (!element->event_nesting_reported)
	{
		element->event_nesting_reported = true;
		Log::Message(Log::LT_WARNING,
			"A '%s' event of %s is not sent: %d events are nested, its own listener raises it again every time.", event_name,
			element->GetAddress().c_str(), Limit);
	}
}

EventNesting::~EventNesting()
{
	innermost = outer;
}

} // namespace Rml
