#pragma once
#include <nlohmann/json.hpp>

#include "../Color/Color.h"

#include <vector>
#include <typeinfo>
#include <fstream>
#include <iomanip>
#include <filesystem>
#include <functional>

namespace Config
{
	struct ConfigVarInitializer
	{
		const char *m_name{ nullptr };
		void *m_ptr{ nullptr };
		size_t m_type_hash{ 0 };
		bool m_no_save{ false };
	};

	inline std::vector<ConfigVarInitializer> vars{};

	// A config section too complex for a single var (the tag list). Saved as one
	// JSON node under m_name; the loader gets the whole config so it can also
	// read keys written by older builds.
	struct ConfigJsonBlock
	{
		const char *m_name{ nullptr };
		std::function<nlohmann::json()> m_fnSave{};
		std::function<void(const nlohmann::json &)> m_fnLoad{};
	};

	inline std::vector<ConfigJsonBlock> jsonBlocks{};

	// Set by the Binds feature: a config save must never write an active bind's
	// override value over the user's own setting, so the overrides are restored
	// right before writing; after a load the old override snapshots are stale
	// and get dropped.
	inline std::function<void()> fnRestoreOverrides{};
	inline std::function<void()> fnOnConfigLoaded{};

	static void Save(const std::filesystem::path& path)
	{
		if (fnRestoreOverrides)
			fnRestoreOverrides();

		std::ofstream output_file(path);

		if (!output_file.is_open())
		{
			return;
		}

		nlohmann::json j{};

		for (const auto &var : vars)
		{
			if (var.m_no_save)
			{
				continue;
			}

			if (var.m_type_hash == typeid(bool).hash_code())
			{
				j[var.m_name] = *static_cast<bool *>(var.m_ptr);
			}

			if (var.m_type_hash == typeid(int).hash_code())
			{
				j[var.m_name] = *static_cast<int *>(var.m_ptr);
			}

			if (var.m_type_hash == typeid(float).hash_code())
			{
				j[var.m_name] = *static_cast<float *>(var.m_ptr);
			}

			if (var.m_type_hash == typeid(Color_t).hash_code())
			{
				auto clr{ *static_cast<Color_t *>(var.m_ptr) };

				j[var.m_name] = { clr.r, clr.g, clr.b, clr.a };
			}

			if (var.m_type_hash == typeid(std::string).hash_code())
			{
				j[var.m_name] = *static_cast<std::string *>(var.m_ptr);
			}
		}

		for (const auto &block : jsonBlocks)
		{
			if (block.m_fnSave)
				j[block.m_name] = block.m_fnSave();
		}

		output_file << std::setw(4) << j;

		output_file.close();
	}

	static void Load(const std::filesystem::path& path)
	{
		std::ifstream input_file(path);

		if (!input_file.is_open())
		{
			return;
		}

		nlohmann::json j{};

		input_file >> j;

		for (const auto &var : vars)
		{
			if (var.m_no_save)
			{
				continue;
			}

			if (j.find(var.m_name) == j.end())
			{
				continue;
			}

			if (var.m_type_hash == typeid(bool).hash_code())
			{
				*static_cast<bool *>(var.m_ptr) = j[var.m_name];
			}

			if (var.m_type_hash == typeid(int).hash_code())
			{
				*static_cast<int *>(var.m_ptr) = j[var.m_name];
			}

			if (var.m_type_hash == typeid(float).hash_code())
			{
				*static_cast<float *>(var.m_ptr) = j[var.m_name];
			}

			if (var.m_type_hash == typeid(Color_t).hash_code())
			{
				Color_t clr{ j[var.m_name][0], j[var.m_name][1], j[var.m_name][2], j[var.m_name][3] };

				*static_cast<Color_t *>(var.m_ptr) = clr;
			}

			if (var.m_type_hash == typeid(std::string).hash_code())
			{
				*static_cast<std::string *>(var.m_ptr) = j[var.m_name];
			}
		}

		// blocks run after the flat vars so they can override them
		for (const auto &block : jsonBlocks)
		{
			if (block.m_fnLoad)
				block.m_fnLoad(j);
		}

		if (fnOnConfigLoaded)
			fnOnConfigLoaded();

		input_file.close();
	}
}

#define CFGVAR(var, val) inline auto var{ val }; \
namespace configvar_initializers\
{\
	inline auto var##_initializer = []()\
	{\
		Config::vars.push_back(Config::ConfigVarInitializer{#var, &var, typeid(var).hash_code(), false });\
		return true;\
	}();\
}

#define CFGVAR_NOSAVE(var, val) inline auto var{ val }; \
namespace configvar_initializers\
{\
	inline auto var##_initializer = []()\
	{\
		Config::vars.push_back(Config::ConfigVarInitializer{#var, &var, typeid(var).hash_code(), true });\
		return true;\
	}();\
}

// A block of config that isn't a flat var (a list, a map...). saveFn returns the json for
// #name, loadFn(const nlohmann::json &) receives it; blocks load after the flat vars.
#define CFG_JSON_BLOCK(name, saveFn, loadFn) namespace configvar_initializers\
{\
	inline auto name##_block = []()\
	{\
		Config::jsonBlocks.push_back(Config::ConfigJsonBlock{#name, saveFn, loadFn});\
		return true;\
	}();\
}