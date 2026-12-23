/*
 * SPDX-FileCopyrightText: 2026 SunFounder
 * SPDX-License-Identifier: Apache-2.0
 */
#include "lua_module_eyes.h"

#include "claw_lua_module.h"
#include "lauxlib.h"
#include "system_ui.h"

#define LUA_EYES_DEFAULT_HOLD_MS 4000
#define LUA_EYES_MIN_HOLD_MS 100
#define LUA_EYES_MAX_HOLD_MS 60000

static int lua_eyes_set(lua_State *L)
{
    const char *expression = luaL_checkstring(L, 1);
    lua_Integer hold_ms = luaL_optinteger(L, 2, LUA_EYES_DEFAULT_HOLD_MS);
    if (hold_ms < LUA_EYES_MIN_HOLD_MS || hold_ms > LUA_EYES_MAX_HOLD_MS) {
        lua_pushnil(L);
        lua_pushfstring(L, "hold_ms must be in %d..%d", LUA_EYES_MIN_HOLD_MS, LUA_EYES_MAX_HOLD_MS);
        return 2;
    }
    esp_err_t err = system_ui_eyes_set_expression(expression, (uint32_t)hold_ms);
    if (err != ESP_OK) {
        lua_pushnil(L);
        lua_pushfstring(L, "eyes.set failed: %s (valid Otto GIF names are listed by the eyes skill)", esp_err_to_name(err));
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int lua_eyes_auto(lua_State *L)
{
    esp_err_t err = system_ui_eyes_resume_auto();
    if (err != ESP_OK) {
        lua_pushnil(L);
        lua_pushfstring(L, "eyes.auto failed: %s", esp_err_to_name(err));
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int lua_eyes_show_photo(lua_State *L)
{
    const char *path = luaL_checkstring(L, 1);
    esp_err_t err = system_ui_eyes_show_photo(path);
    if (err != ESP_OK) {
        lua_pushnil(L);
        lua_pushfstring(L, "eyes.show_photo failed: %s", esp_err_to_name(err));
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int lua_eyes_clear_photo(lua_State *L)
{
    esp_err_t err = system_ui_eyes_clear_photo();
    if (err != ESP_OK) {
        lua_pushnil(L);
        lua_pushfstring(L, "eyes.clear_photo failed: %s", esp_err_to_name(err));
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

int luaopen_eyes(lua_State *L)
{
    static const luaL_Reg s_funcs[] = {
        {"set", lua_eyes_set},
        {"auto", lua_eyes_auto},
        {"show_photo", lua_eyes_show_photo},
        {"clear_photo", lua_eyes_clear_photo},
        {NULL, NULL},
    };
    luaL_newlib(L, s_funcs);
    return 1;
}

esp_err_t lua_module_eyes_register(claw_lua_runtime_handle_t runtime)
{
    return claw_lua_runtime_register_module(runtime, "eyes", luaopen_eyes, NULL, NULL);
}

CLAW_LUA_MODULE_DEFINE(lua_module_eyes_desc, "eyes", lua_module_eyes_register);