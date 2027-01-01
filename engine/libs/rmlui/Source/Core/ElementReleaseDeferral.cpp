#include "ElementReleaseDeferral.h"
#include "../../Include/RmlUi/Core/Element.h"
#include <algorithm>

namespace Rml {

// The outermost deferral of each context that has one.
static Vector<ElementReleaseDeferral*> active_deferrals;
static uint32_t last_id = 0;

ElementReleaseDeferral::ElementReleaseDeferral(Context* context) : context(context)
{
	if (!context || GetActiveId(context) != 0)
		return;
	if (++last_id == 0)
		++last_id;
	id = last_id;
	active_deferrals.push_back(this);
}

ElementReleaseDeferral::~ElementReleaseDeferral()
{
	// (first: destroying the elements may release others, which are not deferred any more)
	if (id != 0)
		active_deferrals.erase(std::find(active_deferrals.begin(), active_deferrals.end(), this));
}

uint32_t ElementReleaseDeferral::GetActiveId(const Context* context)
{
	for (const ElementReleaseDeferral* deferral : active_deferrals)
	{
		if (deferral->context == context)
			return deferral->id;
	}
	return 0;
}

bool ElementReleaseDeferral::Defer(Element* element, uint32_t id)
{
	if (id == 0)
		return false;
	for (ElementReleaseDeferral* deferral : active_deferrals)
	{
		if (deferral->id == id)
		{
			deferral->elements.emplace_back(element);
			return true;
		}
	}
	return false;
}

void ElementReleaseDeferral::ReleaseAll(const Context* context)
{
	for (ElementReleaseDeferral* deferral : active_deferrals)
	{
		if (deferral->context != context)
			continue;
		active_deferrals.erase(std::find(active_deferrals.begin(), active_deferrals.end(), deferral));
		deferral->id = 0;
		deferral->context = nullptr;
		deferral->elements.clear();
		return;
	}
}

bool ElementReleaseDeferral::IsReleased(const Element* element)
{
	const Element* root = nullptr;
	for (const ElementReleaseDeferral* deferral : active_deferrals)
	{
		if (deferral->elements.empty())
			continue;
		if (!root)
		{
			root = element;
			while (const Element* parent = root->GetParentNode())
				root = parent;
		}
		for (const ElementPtr& released : deferral->elements)
		{
			if (released.get() == root)
				return true;
		}
	}
	return false;
}

} // namespace Rml
