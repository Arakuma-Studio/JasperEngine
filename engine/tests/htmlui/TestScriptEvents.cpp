// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Events of the element API (phase 1 §3.9.3) through C++ listeners: DOM names and fields,
// propagation phases, stop(Immediate)Propagation, synthesized change, custom events, and the
// fork patch Event::PreventDefault (§3.14 patch 1).

#include "TestScriptCommon.h"

#include "HtmlUIClock.h"
#include "Input.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControlSelect.h>
#include <RmlUi/Core/Input.h>

#include <functional>

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    class ScriptEventTest : public ScriptTest {};

}

TEST_F(ScriptEventTest, PhasesAndOrder){
    UIElement list = document->getElementById("list");
    UIElement i1 = document->getElementById("i1");
    std::vector<std::string> order;
    list.addEventListener("click", [&](UIEvent& event){
        order.push_back("list-capture-" + std::to_string(event.getEventPhase()));
        EXPECT_TRUE(event.getCurrentTarget() == list);
        EXPECT_TRUE(event.getTarget() == i1);
    }, true);
    list.addEventListener("click", [&](UIEvent& event){ order.push_back("list-bubble-" + std::to_string(event.getEventPhase())); });
    i1.addEventListener("click", [&](UIEvent& event){ order.push_back("i1-" + std::to_string(event.getEventPhase())); });

    i1.click();
    EXPECT_EQ(order, (std::vector<std::string>{"list-capture-1", "i1-2", "list-bubble-3"}));
}

TEST_F(ScriptEventTest, StopPropagation){
    UIElement list = document->getElementById("list");
    UIElement i1 = document->getElementById("i1");
    std::vector<std::string> order;
    list.addEventListener("click", [&](UIEvent&){ order.push_back("list"); });
    uint64_t first = i1.addEventListener("click", [&](UIEvent& event){ order.push_back("first"); event.stopPropagation(); });
    uint64_t second = i1.addEventListener("click", [&](UIEvent&){ order.push_back("second"); });

    i1.click();
    EXPECT_EQ(order, (std::vector<std::string>{"first", "second"}));

    order.clear();
    i1.removeEventListener(first);
    i1.removeEventListener(second);
    i1.addEventListener("click", [&](UIEvent& event){ order.push_back("immediate"); event.stopImmediatePropagation(); });
    i1.addEventListener("click", [&](UIEvent&){ order.push_back("never"); });
    i1.click();
    EXPECT_EQ(order, (std::vector<std::string>{"immediate"}));
}

TEST_F(ScriptEventTest, EventInvalidAfterDispatch){
    UIElement btn = document->getElementById("btn");
    UIEvent kept;
    btn.addEventListener("click", [&](UIEvent& event){
        EXPECT_TRUE(event.isValid());
        kept = event;
    });
    btn.click();
    EXPECT_FALSE(kept.isValid());
    EXPECT_EQ(kept.getType(), "");
    EXPECT_FALSE(kept.getTarget().isValid());
    EXPECT_EQ(kept.getEventPhase(), 0);
    kept.preventDefault();   // harmless
}

// A listener destroys the target of its event: until the event is over, it and the listeners after it read the target as
// it was, out of the document. They read freed memory once, or the element that had taken its place; and where nothing
// else watched the target, its observer block went back to RmlUi's pool twice, so elements made later shared one block.
TEST_F(ScriptEventTest, TheTargetIsReadableAfterAListenerDestroyedIt){
    enum class Action { Clear, Rebuild, Load };
    // (RmlUi keeps plain elements in a pool of its own; an img is on the heap; a text right in a flex container can be hit)
    const std::string markups[] = {"<div class=\"item\" id=\"i1\">one</div>",
                                   "<img class=\"item\" id=\"i1\" style=\"display: block; width: 60px;\"/>",
                                   "<div class=\"item\" id=\"i1\" style=\"display: flex;\">flex text</div>"};
    const char* const names[] = {"div", "img", "flex"};
    const UIRect rect = document->getElementById("i1").getBoundingClientRect();
    const int x = (int)(rect.x + 5), y = (int)(rect.y + rect.height / 2);
    Rml::PointerInput finger;
    finger.id = 5;
    finger.type = Rml::PointerType::Touch;
    finger.position = Rml::Vector2f((float)x, (float)y);

    for (const std::string event : {"click", "mousedown", "mouseup", "mousemove", "pointerdown", "pointerup", "touch click", "touch pointerdown",
                                    "touch pointerup", "wheel", "transitionend"}){
        for (const std::string& markup : markups){
            const std::string kind = names[&markup - markups];
            for (const Action action : {Action::Rebuild, Action::Clear, Action::Load}){
                SCOPED_TRACE(event + " on " + kind + ", action " + std::to_string((int)action));
                const bool touch = event.rfind("touch ", 0) == 0;
                const std::string type = touch ? event.substr(6) : event;
                UIElement list = document->getElementById("list");
                list.setInnerHTML(markup);
                context()->ProcessMouseMove(x, y + 100, 0);
                update();

                int calls = 0, reads = 0;
                std::string id, tag;
                UIElement before, kept;
                const uint64_t destroys = list.addEventListener(type, [&](UIEvent& e){
                    if (++calls > 1)
                        return;
                    before = e.getTarget();
                    ASSERT_TRUE(before.isValid());
                    id = before.getId();
                    tag = before.getTagName();
                    if (action == Action::Load)
                        document->load("ecs/basic.rml");
                    else
                        list.setInnerHTML(action == Action::Rebuild ? markup : "");
                    EXPECT_FALSE(before.isValid());
                });
                // a second listener of the same element, and one further up
                auto read = [&](UIEvent& e){
                    if (calls != 1)
                        return;
                    reads++;
                    kept = e.getTarget();
                    EXPECT_TRUE(kept.isValid());
                    EXPECT_EQ(kept.getId(), id);
                    EXPECT_EQ(kept.getTagName(), tag);
                    EXPECT_EQ(kept.closest(".item").getId(), "i1");
                    EXPECT_FALSE(kept.closest("#list").isValid());
                    EXPECT_FALSE(list.contains(kept));
                    EXPECT_FALSE(kept == document->getElementById("i1"));
                    EXPECT_TRUE(e.getCurrentTarget().isValid());
                };
                const uint64_t second = list.addEventListener(type, read);
                const uint64_t above = document->getElementById("outer").addEventListener(type, read);

                if (touch){
                    context()->ProcessPointerDown(finger);
                    context()->ProcessPointerUp(finger);
                }else if (type == "transitionend"){
                    const double started = HtmlUIClock::now();
                    document->getElementById("i1").setStyle("transition", "opacity 0.1s linear");
                    update();
                    document->getElementById("i1").setStyle("opacity", "0.5");
                    for (int i = 1; i <= 20 && calls == 0; i++){
                        HtmlUIClock::setFixedTime(started + 0.05 * i);
                        update();
                    }
                    HtmlUIClock::setFixedTime(std::nullopt);
                }else{
                    context()->ProcessMouseMove(x, y, 0);
                    if (type == "wheel")
                        context()->ProcessMouseWheel(Rml::Vector2f(0, 1), 0);
                    context()->ProcessMouseButtonDown(0, 0);
                    context()->ProcessMouseButtonUp(0, 0);
                }
                EXPECT_GE(calls, 1);
                EXPECT_EQ(reads, action == Action::Load ? 0 : 2);
                EXPECT_FALSE(kept.isValid());

                // each element has a block of its own
                std::vector<UIElement> made;
                for (int i = 0; i < 6; i++){
                    made.push_back(document->createElement("p"));
                    made.back().setId("made" + std::to_string(i));
                }
                for (int i = 0; i < 6; i++)
                    EXPECT_EQ(made[i].getId(), "made" + std::to_string(i));

                if (action == Action::Load){
                    ASSERT_TRUE(document->load(documentFile()));
                    update();
                }else{
                    document->getElementById("outer").removeEventListener(above);
                    list.removeEventListener(destroys);
                    list.removeEventListener(second);
                }
            }
        }
    }
}

// ... also when a script sets the value, outside of any event (a select and a slider wrote to their freed selves then)
TEST_F(ScriptEventTest, AChangeListenerDestroysTheControlAScriptSets){
    const char* const controls[] = {"<select id='c'><option value='1'>one</option><option value='2'>two</option></select>",
                                    "<input id='c' type='range' min='0' max='10' value='1'/>"};
    for (const char* control : controls){
        for (const bool load : {false, true}){
            SCOPED_TRACE(std::string(control).substr(0, 10) + (load ? ", load" : ", clear"));
            UIElement list = document->getElementById("list");
            list.setInnerHTML(control);
            update();
            UIElement c = document->getElementById("c");
            ASSERT_TRUE(c.isValid());
            int calls = 0;
            c.addEventListener("change", [&](UIEvent&){
                if (++calls > 1)
                    return;
                if (load) document->load("ecs/basic.rml");
                else list.setInnerHTML("");
            });
            c.setValue("2");
            EXPECT_EQ(calls, 1);
            EXPECT_FALSE(c.isValid());
            update();
            ASSERT_TRUE(document->load(documentFile()));
            update();
        }
    }
}

// ... and a select removed with its box open and without the focus (no blur closes it) still listened to the document's scrolling
TEST_F(ScriptEventTest, AnOpenSelectIsRemoved){
    for (const bool load : {false, true}){
        SCOPED_TRACE(load ? "load" : "clear");
        UIElement list = document->getElementById("list");
        list.setInnerHTML("<select id='c'><option value='1'>one</option><option value='2'>two</option></select>");
        update();
        UIElement c = document->getElementById("c");
        c.click();
        update();
        auto* select = rmlui_dynamic_cast<Rml::ElementFormControlSelect*>(context()->GetDocument(0)->GetElementById("c"));
        ASSERT_NE(select, nullptr);
        ASSERT_TRUE(select->IsSelectBoxVisible());
        if (load) document->load("ecs/basic.rml");
        else list.setInnerHTML("");
        EXPECT_FALSE(c.isValid());
        update();
        if (!load)
            document->getElementById("scroller").dispatchEvent("scroll");
        ASSERT_TRUE(document->load(documentFile()));
        update();
    }
}

// ... and the gamepad key that moved the focus kept the element the focus came from
TEST_F(ScriptEventTest, ABlurListenerOfAGamepadKeyLoadsAnotherDocument){
    UIElement btn = document->getElementById("btn");
    btn.setStyle("tab-index", "auto");
    btn.setStyle("nav-down", "#moved");
    document->getElementById("moved").setStyle("tab-index", "auto");
    update();
    btn.focus();
    int calls = 0;
    btn.addEventListener("blur", [&](UIEvent&){
        if (++calls == 1)
            document->load("ecs/basic.rml");
    });
    UIDocumentSystem& system = *scene().getSystem<UIDocumentSystem>();
    EXPECT_TRUE(system.eventOnGamepadKeyDown(0, GamepadUIKey::DPAD_DOWN, false));
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(btn.isValid());
    system.eventOnGamepadKeyUp(0, GamepadUIKey::DPAD_DOWN);
    update();
}

// ... and the wheel has nothing to scroll then
TEST_F(ScriptEventTest, AWheelListenerDestroysTheHoveredElement){
    UIElement list = document->getElementById("list");
    const UIRect rect = document->getElementById("i1").getBoundingClientRect();
    context()->ProcessMouseMove((int)(rect.x + 5), (int)(rect.y + 5), 0);
    int calls = 0;
    list.addEventListener("wheel", [&](UIEvent&){
        calls++;
        list.setInnerHTML("");
    });
    EXPECT_TRUE(context()->ProcessMouseWheel(Rml::Vector2f(0, 1), 0));
    EXPECT_EQ(calls, 1);
}

// A listener of 'change' or 'focus' that raises its event again every time: it recursed until the stack ended (C++), or
// until Lua gave up at 49 levels. The listeners stop at 1000 calls, far beyond the limit.
TEST_F(ScriptEventTest, AListenerThatRaisesItsOwnEventStopsAtTheLimit){
    const std::string select = "<option value='1'>a</option><option value='2'>b</option></select>";
    const struct { const char* name; std::string html; const char* event; std::function<void(UIElement&, UIElement&)> again; const char* lua; } cases[] = {
        {"select", "<select id='c'>" + select, "change",
         [](UIElement& c, UIElement&){ c.setValue(c.getValue() == "1" ? "2" : "1"); }, "c.value = c.value == '1' and '2' or '1'"},
        {"range", "<input id='c' type='range' min='0' max='1000' step='1' value='5'/>", "change",
         [](UIElement& c, UIElement&){ c.setValue(std::to_string(std::stoi(c.getValue()) + 1)); }, "c.value = tostring(math.floor(tonumber(c.value)) + 1)"},
        {"checkbox", "<input id='c' type='checkbox'/>", "change",
         [](UIElement& c, UIElement&){ c.setChecked(!c.getChecked()); }, "c.checked = not c.checked"},
        {"radio", "<input id='c' type='radio' name='r' value='1'/>", "change",
         [](UIElement& c, UIElement&){ c.setChecked(!c.getChecked()); }, "c.checked = not c.checked"},
        {"two selects", "<select id='c'>" + select + "<select id='d'>" + select, "change",
         [](UIElement&, UIElement& d){ d.setValue(d.getValue() == "1" ? "2" : "1"); }, "d.value = d.value == '1' and '2' or '1'"},
        {"focus", "<input id='c' type='text'/><input id='d' type='text'/>", "focus",
         [](UIElement&, UIElement& d){ d.focus(); }, "d:focus()"},
    };
    for (const auto& test : cases){
        for (const int times : {1, 2}){ // a second call for each event must not double them at every level
            SCOPED_TRACE(std::string(test.name) + ", " + std::to_string(times));
            UIElement list = document->getElementById("list");
            auto make = [&]{
                list.setInnerHTML("");
                list.setInnerHTML(test.html);
                update();
                TestSystem::get().clearLogs();
            };
            auto check = [&](int calls, int deepest){
                EXPECT_EQ(deepest, 32);
                EXPECT_LT(calls, 500);
                EXPECT_EQ(TestSystem::get().countLogs(D_LOG_ERROR), 0u) << "Lua's C stack overflow";
                const size_t warnings = TestSystem::get().countLogs(D_LOG_WARN, "is not sent");
                EXPECT_GE(warnings, 1u);
                EXPECT_LE(warnings, 2u) << "one for each element, however often it happens";
            };

            make();
            UIElement c = document->getElementById("c"), d = document->getElementById("d");
            int calls = 0, depth = 0, deepest = 0;
            auto listener = [&](UIElement& self, UIElement& other){
                return [&](UIEvent&){
                    deepest = std::max(deepest, ++depth);
                    for (int i = 0; i < times && calls < 1000; i++){
                        calls++;
                        test.again(self, other);
                    }
                    depth--;
                };
            };
            c.addEventListener(test.event, listener(c, d));
            if (d.isValid())
                d.addEventListener(test.event, listener(d, c));
            test.again(d.isValid() ? d : c, c);
            check(calls, deepest);
            const size_t warnings = TestSystem::get().countLogs(D_LOG_WARN, "is not sent");
            calls = 0;
            update();
            EXPECT_EQ(calls, 0) << "nothing is left for later";
            c.blur();
            d.blur();
            test.again(d.isValid() ? d : c, c);
            EXPECT_GT(calls, 0) << "the next change is told again";
            EXPECT_LT(calls, 500);
            EXPECT_LE(TestSystem::get().countLogs(D_LOG_WARN, "is not sent"), std::max<size_t>(warnings, d.isValid() ? 2 : 1));

            make();
            ASSERT_EQ(lua("calls, depth, deepest = 0, 0, 0\n"
                          "local function listen(c, d)\n"
                          "  c:addEventListener('" + std::string(test.event) + "', function()\n"
                          "    depth = depth + 1; deepest = math.max(deepest, depth)\n"
                          "    for i = 1, " + std::to_string(times) + " do if calls < 1000 then calls = calls + 1; " + test.lua + " end end\n"
                          "    depth = depth - 1\n"
                          "  end)\n"
                          "end\n"
                          "local c, d = doc:getElementById('c'), doc:getElementById('d')\n"
                          "listen(c, d)\n"
                          "if d then listen(d, c); c, d = d, c end\n" + test.lua), "");
            check(std::stoi(luaString("calls")), std::stoi(luaString("deepest")));
        }
    }
}

// What ends by itself is as it was: the listener has run when setting the value returns, and a chain through different
// controls goes on beyond the limit
TEST_F(ScriptEventTest, ChangeEventsThatSettleAreNotLimited){
    UIElement list = document->getElementById("list");
    list.setInnerHTML("<input id='c' type='range' min='0' max='100' step='1' value='5'/>");
    update();
    UIElement range = document->getElementById("c");
    std::vector<float> seen;
    auto value = [&]{ return std::stof(range.getValue()); };
    range.addEventListener("change", [&](UIEvent&){
        seen.push_back(value());
        if (value() > 50)
            range.setValue("50");
    });
    range.setValue("80");
    EXPECT_EQ(seen, (std::vector<float>{80, 50}));
    EXPECT_EQ(value(), 50);

    const int count = 40;
    std::string html;
    for (int i = 0; i < count; i++)
        html += "<input id='b" + std::to_string(i) + "' type='checkbox'/>";
    list.setInnerHTML(html);
    update();
    std::vector<UIElement> boxes;
    for (int i = 0; i < count; i++)
        boxes.push_back(document->getElementById("b" + std::to_string(i)));
    int calls = 0;
    for (int i = 0; i < count; i++){
        boxes[i].addEventListener("change", [&, i](UIEvent&){
            calls++;
            if (i + 1 < count)
                boxes[i + 1].setChecked(boxes[i].getChecked());
        });
    }
    boxes[0].setChecked(true);
    EXPECT_EQ(calls, count);
    EXPECT_TRUE(boxes.back().getChecked());
    EXPECT_EQ(TestSystem::get().countLogs(D_LOG_WARN, "is not sent"), 0u);
}

TEST_F(ScriptEventTest, MouseFields){
    UIElement btn = document->getElementById("btn");
    std::vector<int> buttons;
    float x = 0, y = 0;
    btn.addEventListener("mousedown", [&](UIEvent& event){
        buttons.push_back(event.getButton());
        x = event.getClientX();
        y = event.getClientY();
    });

    context()->ProcessMouseMove(350, 40, 0);
    // RmlUi: 0 left, 1 right, 2 middle -> DOM 0, 2, 1
    for (int button = 0; button < 3; button++){
        context()->ProcessMouseButtonDown(button, 0);
        context()->ProcessMouseButtonUp(button, 0);
    }
    EXPECT_EQ(buttons, (std::vector<int>{0, 2, 1}));
    EXPECT_FLOAT_EQ(x, 350.0f);
    EXPECT_FLOAT_EQ(y, 40.0f);
}

TEST_F(ScriptEventTest, WheelAndModifiers){
    UIElement scroller = document->getElementById("scroller");
    float dx = -1, dy = -1;
    std::string type;
    scroller.addEventListener("wheel", [&](UIEvent& event){
        type = event.getType();
        dx = event.getDeltaX();
        dy = event.getDeltaY();
    });
    context()->ProcessMouseMove(50, 225, 0);
    context()->ProcessMouseWheel(Rml::Vector2f(0.0f, 2.0f), 0);
    EXPECT_EQ(type, "wheel");
    EXPECT_FLOAT_EQ(dx, 0.0f);
    EXPECT_FLOAT_EQ(dy, 2.0f);

    UIElement text = document->getElementById("text");
    bool ctrl = false, shift = false, alt = true, meta = true;
    text.addEventListener("keydown", [&](UIEvent& event){
        ctrl = event.getCtrlKey();
        shift = event.getShiftKey();
        alt = event.getAltKey();
        meta = event.getMetaKey();
    });
    text.focus();
    context()->ProcessKeyDown(Rml::Input::KI_A, Rml::Input::KM_CTRL | Rml::Input::KM_SHIFT);
    EXPECT_TRUE(ctrl);
    EXPECT_TRUE(shift);
    EXPECT_FALSE(alt);
    EXPECT_FALSE(meta);
}

TEST_F(ScriptEventTest, KeyFields){
    UIElement text = document->getElementById("text");
    struct Key { std::string key, code; int keyCode; bool repeat; std::string type; };
    std::vector<Key> keys;
    auto record = [&](UIEvent& event){
        keys.push_back({event.getKey(), event.getCode(), event.getKeyCode(), event.isRepeat(), event.getType()});
    };
    text.addEventListener("keydown", record);
    text.addEventListener("keyup", record);
    text.focus();

    context()->ProcessKeyDown(Rml::Input::KI_A, Rml::Input::KM_SHIFT);
    context()->ProcessKeyDown(Rml::Input::KI_A, Rml::Input::KM_SHIFT);   // held: a repeat
    context()->ProcessKeyUp(Rml::Input::KI_A, 0);
    context()->ProcessKeyDown(Rml::Input::KI_A, 0);
    context()->ProcessKeyUp(Rml::Input::KI_A, 0);
    context()->ProcessKeyDown(Rml::Input::KI_RETURN, 0);
    context()->ProcessKeyUp(Rml::Input::KI_RETURN, 0);
    context()->ProcessKeyDown(Rml::Input::KI_1, Rml::Input::KM_SHIFT);
    context()->ProcessKeyUp(Rml::Input::KI_1, Rml::Input::KM_SHIFT);

    ASSERT_EQ(keys.size(), 9u);
    EXPECT_EQ(keys[0].key, "A");
    EXPECT_EQ(keys[0].code, "KeyA");
    EXPECT_EQ(keys[0].keyCode, D_KEY_A);
    EXPECT_FALSE(keys[0].repeat);
    EXPECT_TRUE(keys[1].repeat);
    EXPECT_EQ(keys[2].type, "keyup");
    EXPECT_EQ(keys[2].key, "a");
    EXPECT_FALSE(keys[2].repeat);
    EXPECT_EQ(keys[3].key, "a");
    EXPECT_FALSE(keys[3].repeat);
    EXPECT_EQ(keys[5].key, "Enter");
    EXPECT_EQ(keys[5].code, "Enter");
    EXPECT_EQ(keys[5].keyCode, D_KEY_ENTER);
    EXPECT_EQ(keys[7].key, "!");
    EXPECT_EQ(keys[7].code, "Digit1");

    // not a key event: defaults
    UIElement btn = document->getElementById("btn");
    std::string clickKey = "x";
    int clickCode = -1;
    btn.addEventListener("click", [&](UIEvent& event){ clickKey = event.getKey(); clickCode = event.getKeyCode(); });
    btn.click();
    EXPECT_EQ(clickKey, "");
    EXPECT_EQ(clickCode, 0);
}

TEST_F(ScriptEventTest, InputChangeAndTextInput){
    UIElement text = document->getElementById("text");
    int inputs = 0, changes = 0;
    std::string typed;
    text.addEventListener("input", [&](UIEvent& event){ inputs++; EXPECT_EQ(event.getType(), "input"); });
    text.addEventListener("change", [&](UIEvent& event){ changes++; EXPECT_EQ(event.getType(), "change"); });
    text.addEventListener("textinput", [&](UIEvent& event){ typed += event.getData(); });

    text.focus();
    update();
    context()->ProcessTextInput("ab");
    update();
    EXPECT_GT(inputs, 0);
    EXPECT_EQ(changes, 0) << "a text field changes on blur";
    EXPECT_EQ(typed, "ab");
    text.blur();
    EXPECT_EQ(changes, 1);

    // focus and blur without an edit: no change
    text.focus();
    text.blur();
    EXPECT_EQ(changes, 1);

    // a checkbox changes when toggled; a listener on an ancestor hears it (bubbles)
    int boxChanges = 0, bodyChanges = 0;
    UIElement check = document->getElementById("check");
    check.addEventListener("change", [&](UIEvent&){ boxChanges++; });
    document->getBody().addEventListener("change", [&](UIEvent&){ bodyChanges++; });
    check.click();
    EXPECT_TRUE(check.getChecked());
    EXPECT_EQ(boxChanges, 1);
    EXPECT_EQ(bodyChanges, 1);
}

TEST_F(ScriptEventTest, CustomEvents){
    UIElement i1 = document->getElementById("i1");
    UIElement list = document->getElementById("list");
    UIValue received;
    int heard = 0;
    list.addEventListener("score", [&](UIEvent& event){
        heard++;
        received = event.getDetail();
        EXPECT_EQ(event.getType(), "score");
    });

    UIValue detail = UIValue::object();
    detail["points"] = 10;
    detail["name"] = "ann";
    EXPECT_TRUE(i1.dispatchEvent("score", detail));
    EXPECT_EQ(heard, 1);
    EXPECT_TRUE(received == detail);

    // not bubbling: the ancestor does not hear it
    EXPECT_TRUE(i1.dispatchEvent("score", detail, false));
    EXPECT_EQ(heard, 1);

    // prevented: false
    i1.addEventListener("score", [](UIEvent& event){ event.preventDefault(); EXPECT_TRUE(event.isDefaultPrevented()); });
    EXPECT_FALSE(i1.dispatchEvent("score"));
}

TEST_F(ScriptEventTest, UnsupportedEventsWarn){
    UIElement btn = document->getElementById("btn");
    EXPECT_EQ(btn.addEventListener("contextmenu", [](UIEvent&){}), 0u);
    EXPECT_EQ(btn.addEventListener("beforeinput", [](UIEvent&){}), 0u);
    EXPECT_EQ(TestSystem::get().countLogs(D_LOG_WARN, "supported: click"), 2u);
    // Touch Events: Pointer Events cover them (ui-multitouch)
    EXPECT_EQ(btn.addEventListener("touchstart", [](UIEvent&){}), 0u);
    EXPECT_EQ(TestSystem::get().countLogs(D_LOG_WARN, "use the Pointer Events"), 1u);
    // the pointer events and mouseenter / mouseleave are supported now
    EXPECT_NE(btn.addEventListener("pointerdown", [](UIEvent&){}), 0u);
    EXPECT_NE(btn.addEventListener("mouseenter", [](UIEvent&){}), 0u);
    TestSystem::get().clearLogs();
}

TEST_F(ScriptEventTest, ListenersFreedWithTheirElements){
    UIElement list = document->getElementById("list");
    auto listResource = std::make_shared<int>(1);
    auto childResource = std::make_shared<int>(2);
    std::weak_ptr<int> listLifetime = listResource;
    std::weak_ptr<int> childLifetime = childResource;
    list.addEventListener("click", [listResource](UIEvent&){});
    document->getElementById("i1").addEventListener("click", [childResource](UIEvent&){});
    listResource.reset();
    childResource.reset();
    ASSERT_FALSE(listLifetime.expired());
    ASSERT_FALSE(childLifetime.expired());

    list.setInnerHTML("");
    EXPECT_TRUE(childLifetime.expired());
    EXPECT_FALSE(listLifetime.expired());
    ASSERT_TRUE(document->load("ecs/basic.rml"));
    update();
    EXPECT_TRUE(listLifetime.expired());
}

// ---- fork patch FX-REMOVE: a listener takes away elements the context is in the middle of (the use after free shows under
// ASan; what these compare is what differs without it) ----

TEST_F(ScriptEventTest, ATransitionListenerReplacesItsElement){
    for (const char* replaced : {"list", "outer"}){
        ASSERT_TRUE(document->load(documentFile()));
        update();
        UIElement item = document->getElementById("i1");
        Rml::ObserverPtr<Rml::Element> observed = context()->GetRootElement()->GetElementById("i1")->GetObserverPtr();
        int calls = 0;
        bool aliveInItsUpdate = false;
        item.addEventListener("transitionrun", [&](UIEvent&){
            calls++;
            document->getElementById(replaced).setInnerHTML("<div id='new'>new</div>");
            aliveInItsUpdate = (bool)observed;
            EXPECT_FALSE(item.isValid()) << replaced << ": in memory, but not for scripts";
        });
        item.setStyle("transition", "height 1s linear");
        update();
        item.setStyle("height", "60px");
        for (int i = 0; i < 3; i++)
            update();
        EXPECT_EQ(calls, 1) << replaced;
        EXPECT_TRUE(aliveInItsUpdate) << replaced << ": destroyed in the middle of its own update";
        EXPECT_FALSE((bool)observed) << replaced;
        EXPECT_FALSE(item.isValid()) << replaced;
        EXPECT_TRUE(document->getElementById("new").isValid()) << replaced;
    }
}

TEST_F(ScriptEventTest, AFocusChangeListenerRemovesWhatGetsTheFocus){
    for (const char* event : {"blur", "focus"}){
        for (const char* instead : {"", "btn"}){
            SCOPED_TRACE(std::string(event) + " " + instead);
            ASSERT_TRUE(document->load(documentFile()));
            update();
            UIElement text = document->getElementById("text");
            UIElement check = document->getElementById("check");
            bool removed = false;
            (std::string(event) == "blur" ? text : check).addEventListener(event, [&](UIEvent&){
                if (removed)
                    return;
                removed = true;
                check.remove();
                if (instead[0])
                    document->getElementById(instead).focus();
            });
            text.focus();
            Rml::Element* root = context()->GetRootElement();
            ASSERT_NE(root->GetElementById("check"), nullptr);
            EXPECT_FALSE(root->GetElementById("check")->Focus());
            EXPECT_TRUE(removed);
            EXPECT_EQ(context()->GetFocusElement(), instead[0] ? root->GetElementById(instead) : nullptr);
            // on the ancestors of what has the focus only
            EXPECT_EQ(document->getBody().isPseudoClassSet("focus-within"), instead[0] != 0);
            EXPECT_EQ(document->getElementById("btn").isPseudoClassSet("focus-within"), instead[0] != 0);
            EXPECT_FALSE(check.isPseudoClassSet("focus"));
            EXPECT_FALSE(check.isPseudoClassSet("focus-within"));
            // (so that no case leaves the next one an element that is gone as the focused one)
            text.focus();
        }
    }
}

// (without the patch this one fails under ASan only: nothing else tells the freed element from a live one)
TEST_F(ScriptEventTest, APointerListenerDestroysWhatThePointerEnters){
    update();
    Rml::ObserverPtr<Rml::Element> entered = context()->GetRootElement()->GetElementById("tall")->GetObserverPtr();
    bool wasEntered = false;
    document->getElementById("moved").addEventListener("pointerout", [&](UIEvent&){
        wasEntered = context()->GetHoverElement() == entered.get();
        document->getElementById("scroller").setInnerHTML("");
    });
    context()->ProcessMouseMove(60, 310, 0);    // over #moved
    context()->ProcessMouseMove(50, 220, 0);    // to #tall, which goes
    EXPECT_TRUE(wasEntered);
    EXPECT_FALSE((bool)entered);
    update();
    context()->ProcessMouseMove(350, 40, 0);
    Rml::Element* hover = context()->GetHoverElement();
    EXPECT_TRUE(hover && hover->GetContext() == context());
}

TEST_F(ScriptEventTest, APointerListenerDetachesWhatThePointerEnters){
    update();
    UIElement scroller = document->getElementById("scroller");
    Rml::ObserverPtr<Rml::Element> entered = context()->GetRootElement()->GetElementById("scroller")->GetObserverPtr();
    document->getElementById("moved").addEventListener("mouseout", [&](UIEvent&){ scroller.remove(); });
    context()->ProcessMouseMove(60, 310, 0);    // over #moved
    context()->ProcessMouseMove(50, 220, 0);    // to #scroller, which goes
    ASSERT_TRUE(scroller.isValid());
    EXPECT_FALSE(scroller.isPseudoClassSet("hover")) << "counted as hovered after it left";
    // destroyed when no script holds it any more: the count of it must not outlive it (ASan: the unload of the document reads it)
    scroller = UIElement();
    update();
    EXPECT_FALSE((bool)entered);
    ASSERT_TRUE(document->load(documentFile()));
    update();
}

TEST_F(ScriptEventTest, APressListenerRemovesWhatIsPressed){
    // the mouse: the element goes before the press has marked it active
    update();
    UIElement button = document->getElementById("btn");
    button.addEventListener("mousedown", [&](UIEvent&){ button.remove(); });
    context()->ProcessMouseMove(390, 50, 0);
    context()->ProcessMouseButtonDown(0, 0);
    ASSERT_TRUE(button.isValid());
    EXPECT_TRUE(context()->ProcessMouseLeave()) << "still pressed";
    context()->ProcessMouseButtonUp(0, 0);

    // a finger: the focus change of the press takes it away
    ASSERT_TRUE(document->load(documentFile()));
    update();
    UIElement text = document->getElementById("text");
    UIElement scroller = document->getElementById("scroller");
    text.addEventListener("blur", [&](UIEvent&){ scroller.remove(); });
    text.focus();
    Rml::PointerInput finger;
    finger.id = 7;
    finger.type = Rml::PointerType::Touch;
    finger.position = {50, 220};
    context()->ProcessPointerDown(finger);
    ASSERT_TRUE(scroller.isValid());
    EXPECT_FALSE(scroller.getParentElement().isValid());
    EXPECT_TRUE(context()->ProcessPointerLeave(finger.id)) << "still pressed";
    context()->ProcessPointerUp(finger);
}

TEST_F(ScriptEventTest, ADetachListenerRemovesAnotherHoveredElement){
    for (bool inner : {true, false}){
        SCOPED_TRACE(inner);
        ASSERT_TRUE(document->load(documentFile()));
        update();
        UIElement label = document->getElementById("label");
        UIElement button = document->getElementById("btn");
        const UIRect rect = label.getBoundingClientRect();
        context()->ProcessMouseMove((int)(rect.left + rect.right) / 2, (int)(rect.top + rect.bottom) / 2, 0);
        ASSERT_EQ(context()->GetHoverElement(), context()->GetRootElement()->GetElementById("label"));
        // removing one sends it mouseout, whose listener removes the other
        UIElement first = inner ? label : button;
        UIElement second = inner ? button : label;
        bool removed = false;
        first.addEventListener("mouseout", [&](UIEvent&){
            if (!removed){
                removed = true;
                second.remove();
            }
        });
        first.remove();
        EXPECT_TRUE(removed);
        int left = 0;
        label.addEventListener("mouseout", [&](UIEvent&){ left++; });
        button.addEventListener("mouseout", [&](UIEvent&){ left++; });
        context()->ProcessMouseMove(60, 310, 0);
        EXPECT_EQ(left, 0) << "an element that is gone was still hovered";
    }
}

TEST_F(ScriptEventTest, ADetachListenerRemovesAChildOfWhatIsDetached){
    for (const char* goes : {"a", "b"}){
        SCOPED_TRACE(goes);
        ASSERT_TRUE(document->load(documentFile()));
        UIElement button = document->getElementById("btn");
        button.setInnerHTML("<span id='a'>aaa</span><span id='b'>b</span><span id='c'>c</span>");
        update();
        UIElement hovered = document->getElementById("a");
        UIElement gone = document->getElementById(goes);
        Rml::ObserverPtr<Rml::Element> last = context()->GetRootElement()->GetElementById("c")->GetObserverPtr();
        const UIRect rect = hovered.getBoundingClientRect();
        context()->ProcessMouseMove((int)(rect.left + rect.right) / 2, (int)(rect.top + rect.bottom) / 2, 0);
        ASSERT_EQ(context()->GetHoverElement(), context()->GetRootElement()->GetElementById("a"));
        // the button's children are detached one by one: the first is sent mouseout
        int calls = 0;
        hovered.addEventListener("mouseout", [&](UIEvent&){
            if (++calls == 1)
                gone.remove();
        });
        button.remove();
        EXPECT_EQ(calls, 1) << "sent again by the removal in the listener";
        EXPECT_FALSE(gone.getParentElement().isValid());
        ASSERT_TRUE((bool)last);
        EXPECT_EQ(last->GetOwnerDocument(), nullptr) << "a child kept the document it left";
    }
}

TEST_F(ScriptEventTest, ADetachListenerDestroysWhatIsDetached){
    document->getElementById("btn").setInnerHTML("<span id='a'>aaa</span>");
    update();
    Rml::Element* button = context()->GetRootElement()->GetElementById("btn");
    Rml::ObserverPtr<Rml::Element> hovered = context()->GetRootElement()->GetElementById("a")->GetObserverPtr();
    UIElement label = document->getElementById("a");
    const UIRect rect = label.getBoundingClientRect();
    context()->ProcessMouseMove((int)(rect.left + rect.right) / 2, (int)(rect.top + rect.bottom) / 2, 0);
    ASSERT_EQ(context()->GetHoverElement(), hovered.get());
    int calls = 0;
    bool aliveInItsDetach = false;
    label.addEventListener("mouseout", [&](UIEvent&){
        if (++calls > 1)
            return;
        // (a script's handle of the button is invalid here: only engine code gets to do this)
        EXPECT_FALSE(document->getElementById("btn").isValid());
        button->SetInnerRML("");
        aliveInItsDetach = (bool)hovered;
    });
    Rml::ElementPtr removed = button->GetParentNode()->RemoveChild(button);
    EXPECT_EQ(removed.get(), button);
    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(aliveInItsDetach) << "destroyed in the middle of its own detach";
    EXPECT_FALSE((bool)hovered);
}

TEST_F(ScriptEventTest, ARemovalListenerDestroysTheParent){
    struct Case { const char* name; std::function<void(UIElement& parent, UIElement& kid, UIElement& other)> run; };
    const Case cases[] = {
        {"remove", [](UIElement&, UIElement& kid, UIElement&){ kid.remove(); }},
        {"innerHTML", [](UIElement& parent, UIElement&, UIElement&){ parent.setInnerHTML("<b>x</b>"); }},
        {"outerHTML", [](UIElement&, UIElement& kid, UIElement&){ kid.setOuterHTML("<b>x</b>"); }},
        {"textContent", [](UIElement& parent, UIElement&, UIElement&){ parent.setTextContent("x"); }},
        {"replaceChild", [](UIElement& parent, UIElement& kid, UIElement& other){ parent.replaceChild(other, kid); }},
        {"appendChild", [](UIElement& parent, UIElement& kid, UIElement&){ EXPECT_FALSE(parent.appendChild(kid).isValid()); }},
        {"insertBefore", [](UIElement& parent, UIElement& kid, UIElement& other){ EXPECT_FALSE(parent.insertBefore(kid, other).isValid()); }},
    };
    // the hovered child is sent mouseout as it goes; when the focused one goes, its parent gets the focus
    for (const char* event : {"mouseout", "blur"}){
        for (const Case& test : cases){
            SCOPED_TRACE(std::string(event) + " " + test.name);
            ASSERT_TRUE(document->load(documentFile()));
            UIElement outer = document->getElementById("outer");
            outer.setInnerHTML("<div id='parent'><button id='kid' style='display: block; width: 60px; height: 20px;'>kid</button>"
                               "<p id='other'>other</p></div>");
            update();
            UIElement parent = document->getElementById("parent");
            UIElement kid = document->getElementById("kid");
            UIElement other = document->getElementById("other");
            Rml::ObserverPtr<Rml::Element> observed = context()->GetRootElement()->GetElementById("parent")->GetObserverPtr();
            if (std::string(event) == "blur"){
                context()->ProcessMouseMove(350, 340, 0);
                kid.focus();
                ASSERT_EQ(context()->GetFocusElement(), context()->GetRootElement()->GetElementById("kid"));
            }else{
                const UIRect rect = kid.getBoundingClientRect();
                context()->ProcessMouseMove((int)(rect.left + rect.right) / 2, (int)(rect.top + rect.bottom) / 2, 0);
                ASSERT_EQ(context()->GetHoverElement(), context()->GetRootElement()->GetElementById("kid"));
            }
            int calls = 0;
            bool aliveInTheRemoval = false;
            kid.addEventListener(event, [&](UIEvent&){
                if (++calls > 1)
                    return;
                outer.setInnerHTML("<div id='new'>new</div>");
                aliveInTheRemoval = (bool)observed;
            });
            test.run(parent, kid, other);
            // (blur comes twice, with the patch or without: the listener's own removal moves the focus again)
            EXPECT_EQ(calls, std::string(event) == "blur" ? 2 : 1);
            EXPECT_TRUE(aliveInTheRemoval) << "destroyed in the middle of the removal of its child";
            EXPECT_FALSE((bool)observed);
            EXPECT_FALSE(parent.isValid());
            EXPECT_EQ(outer.getInnerHTML(), "<div id=\"new\">new</div>");
            update();
            document->getElementById("text").focus();
        }
    }
}

TEST_F(ScriptEventTest, ADragListenerRemovesWhatTheDragEnters){
    for (const char* event : {"dragout", "dragdrop"}){
        SCOPED_TRACE(event);
        ASSERT_TRUE(document->load(documentFile()));
        document->getElementById("btn").setStyle("drag", "drag-drop");
        update();
        UIElement scroller = document->getElementById("scroller");
        int removed = 0, sent = 0;
        document->getElementById("moved").addEventListener("dragout", [&](UIEvent&){
            removed++;
            scroller.remove();
        });
        context()->ProcessMouseMove(350, 40, 0);
        context()->ProcessMouseButtonDown(0, 0);
        context()->ProcessMouseMove(60, 310, 0);    // over #moved
        context()->ProcessMouseMove(50, 220, 0);    // to #scroller, which goes
        EXPECT_EQ(removed, 1);
        scroller.addEventListener(event, [&](UIEvent&){ sent++; });
        // the drag moves on, or drops at once
        if (std::string(event) == "dragout")
            context()->ProcessMouseMove(350, 40, 0);
        context()->ProcessMouseButtonUp(0, 0);
        EXPECT_EQ(sent, 0) << "the drag still held the element that is gone";
    }
}

// ---- fork patch: Event::PreventDefault ----

TEST_F(ScriptEventTest, PreventDefaultKeepsCheckboxUnchecked){
    UIElement check = document->getElementById("check");
    check.addEventListener("click", [](UIEvent& event){ event.preventDefault(); });
    check.click();
    EXPECT_FALSE(check.getChecked());

    // the same click through the pointer
    UIRect rect = check.getBoundingClientRect();
    context()->ProcessMouseMove((int)(rect.x + rect.width / 2), (int)(rect.y + rect.height / 2), 0);
    context()->ProcessMouseButtonDown(0, 0);
    context()->ProcessMouseButtonUp(0, 0);
    EXPECT_FALSE(check.getChecked());
}

TEST_F(ScriptEventTest, PreventDefaultOnKeyDown){
    UIElement text = document->getElementById("text");
    text.setValue("");
    text.focus();
    update();

    bool prevent = true;
    text.addEventListener("keydown", [&](UIEvent& event){ if (prevent) event.preventDefault(); });

    // a prevented key down is consumed, and the text it produces is not inserted
    EXPECT_FALSE(context()->ProcessKeyDown(Rml::Input::KI_A, 0));
    EXPECT_FALSE(context()->ProcessTextInput("a"));
    context()->ProcessKeyUp(Rml::Input::KI_A, 0);
    EXPECT_EQ(text.getValue(), "");

    prevent = false;
    context()->ProcessKeyDown(Rml::Input::KI_B, 0);
    context()->ProcessTextInput("b");
    context()->ProcessKeyUp(Rml::Input::KI_B, 0);
    EXPECT_EQ(text.getValue(), "b");

    // a capture listener of an ancestor prevents the field's own key handling (Backspace)
    document->getBody().addEventListener("keydown", [](UIEvent& event){ event.preventDefault(); }, true);
    context()->ProcessKeyDown(Rml::Input::KI_BACK, 0);
    context()->ProcessKeyUp(Rml::Input::KI_BACK, 0);
    EXPECT_EQ(text.getValue(), "b");
}

TEST_F(ScriptEventTest, PreventDefaultOnWheelStopsScrolling){
    UIElement scroller = document->getElementById("scroller");
    scroller.addEventListener("wheel", [](UIEvent& event){ event.preventDefault(); });
    context()->ProcessMouseMove(50, 225, 0);
    EXPECT_FALSE(context()->ProcessMouseWheel(Rml::Vector2f(0.0f, 3.0f), 0));
    for (int i = 0; i < 10; i++)
        update();
    EXPECT_FLOAT_EQ(scroller.getScrollTop(), 0.0f);
}
