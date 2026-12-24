#include "UpdateControlToServerHandler.h"
//#include "Logger.h"
#include "tcp-client.h"
#include "key-symbols.h"
#include "controlled-struct.h"
#include <cstddef>

namespace
{

//------------------------------------------------------------------------------
/// Дополнить массив управляющих клавиш виртуальными кодами Windows (VK_*):
/// латинские строчные 'a'..'z' -> 'A'..'Z' (VK_A = 0x41 ... VK_Z = 0x5A).
/// Раскладка (рус/англ) меняет keyBase у vsg/Qt, у VK-кода она не важна -
/// поэтому тангента рации (V) в кабине срабатывает в любой раскладке.
/// Цифры, numpad и функциональные клавиши не дублируем.
//------------------------------------------------------------------------------
void appendRawVirtualKeys(std::set<std::uint16_t>& keys)
{
    if (keys.empty())
    {
        return;
    }

    std::set<std::uint16_t> raw;
    for (const std::uint16_t key : keys)
    {
        if ((key >= KEY_A) && (key <= KEY_Z))
        {
            raw.insert(static_cast<std::uint16_t>(key - KEY_A + 'A'));
        }
    }
    keys.insert(raw.begin(), raw.end());
}

} // namespace

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
UpdateControlToServerHandler::UpdateControlToServerHandler(TcpClient* tc)
    : _tcp_client(tc)
{

}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::apply(vsg::KeyPressEvent& keyPress)
{
//    LOG_INFO("press %u", keyPress.keyBase);
    // Массив нажатых клавиш для сервера
    if (KeySymbolsRRS.count(keyPress.keyBase))
    {
        auto result = _pressed_keys.insert(keyPress.keyBase);
        if (result.second)
        {
            sendControlToServer();
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::apply(vsg::KeyReleaseEvent& keyRelease)
{
//    LOG_INFO("release %u", keyRelease.keyBase);
    if (_pressed_keys.erase(keyRelease.keyBase))
    {
        sendControlToServer();
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::changeCurrentVehicle(int current_idx, int controlled_idx, int cabine_idx)
{
    if ((current_idx < 0) || (controlled_idx < 0))
    {
        return;
    }

    _current_idx = current_idx;
    _controlled_idx = controlled_idx;
    _controlled_cabine_idx = cabine_idx;
    sendControlToServer();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::setNeedDebugMsg(bool is_needed)
{
    _is_needed_debug_msg = is_needed;
    sendControlToServer();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::setSpeedFactor(int speed_factor)
{
    _tcp_client->sendSimSpeedCommand(speed_factor);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::apply([[maybe_unused]] vsg::FocusInEvent& focusIn)
{
    sendControlToServer();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::apply([[maybe_unused]] vsg::FocusOutEvent& focusOut)
{
    sendEmptyControlToServer();
    _pressed_keys.clear();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::sendControlToServer()
{
    // Если массив нажатых клавиш пустой
    // отправляем пустое управление
    if (_pressed_keys.empty())
    {
        sendEmptyControlToServer();
        return;
    }

    // Если массив нажатых клавиш содержит только Shift, Ctrl, Alt
    // отправляем пустое управление
    constexpr KeySymbol modifier_keys[] = {KEY_Shift_L, KEY_Shift_R, KEY_Control_L, KEY_Control_R, KEY_Alt_L, KEY_Alt_R};
    std::size_t modifiers_size = 0;
    for (std::uint16_t key : modifier_keys)
    {
        if (_pressed_keys.count(key))
        {
            ++modifiers_size;
        }
    }

    if (_pressed_keys.size() == modifiers_size)
    {
        sendEmptyControlToServer();
        return;
    }

    controlled_t controlled;
    controlled.current_vehicle = _current_idx;
    controlled.controlled_vehicle = _controlled_idx;
    controlled.controlled_cabine_idx = _controlled_cabine_idx;
    controlled.need_debug_msg = _is_needed_debug_msg;

    // Отправляем массив управляющих клавиш
    for (auto key : _pressed_keys)
    {
        // F-клавиши не отправляем без модификаторов Shift, Ctrl или Alt
        if ((key >= KEY_F1) && (key <= KEY_F12) && (modifiers_size == 0))
        {
            continue;
        }
        controlled.pressed_keys.push_back(key);
    }

    // Раскладконезависимая передача: вместе с keyBase ('v', 'м'...) шлём
    // виртуальный код Windows (VK_V = 0x56). Модуль ТУ10 читает его для
    // тангенты рации, кабина переключает статус карточки на ПЕРЕДАЧА сразу.
    {
        std::set<std::uint16_t> with_raw(_pressed_keys.begin(), _pressed_keys.end());
        appendRawVirtualKeys(with_raw);

        controlled_t routed;
        routed.current_vehicle = _current_idx;
        routed.controlled_vehicle = _controlled_idx;
        routed.controlled_cabine_idx = _controlled_cabine_idx;
        routed.need_debug_msg = _is_needed_debug_msg;

        for (const std::uint16_t key : with_raw)
        {
            if ((key >= KEY_F1) && (key <= KEY_F12) && (modifiers_size == 0))
            {
                continue;
            }
            routed.pressed_keys.push_back(key);
        }

        controlled = routed;
    }

    _tcp_client->sendVehicleControl(controlled.serialize());
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::sendEmptyControlToServer()
{
    // Отправляем пустой пустой массив управляющих клавиш
    controlled_t controlled;
    controlled.current_vehicle = _current_idx;
    controlled.controlled_vehicle = _controlled_idx;
    controlled.controlled_cabine_idx = _controlled_cabine_idx;
    controlled.need_debug_msg = _is_needed_debug_msg;
    controlled.pressed_keys.clear();

    _tcp_client->sendVehicleControl(controlled.serialize());
}
