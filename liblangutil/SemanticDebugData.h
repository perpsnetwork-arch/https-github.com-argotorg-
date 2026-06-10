/*
	This file is part of solidity.

	solidity is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	solidity is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with solidity.  If not, see <http://www.gnu.org/licenses/>.
*/
// SPDX-License-Identifier: GPL-3.0

#pragma once

#include <liblangutil/SourceLocation.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace solidity::langutil
{

struct SemanticDebugVariableLocation
{
	enum class Kind
	{
		Stack,
		Storage,
		TransientStorage,
		Memory,
		Calldata,
		Immutable,
		Constant,
		OptimizedOut
	};

	Kind kind = Kind::OptimizedOut;
	std::optional<std::string> pointerID;
};

struct SemanticDebugType
{
	enum class Class
	{
		Elementary,
		Complex,
		Unknown
	};

	enum class Kind
	{
		Uint,
		Int,
		Ufixed,
		Fixed,
		Bool,
		Bytes,
		String,
		Address,
		Contract,
		Enum,
		Alias,
		Tuple,
		Array,
		Mapping,
		Struct,
		Function,
		Unknown
	};

	Class typeClass = Class::Unknown;
	Kind kind = Kind::Unknown;
	std::optional<unsigned> bits;
	std::optional<unsigned> places;
	std::optional<unsigned> bytes;
	std::optional<std::string> dataLocation;
	std::optional<bool> payable;
	std::optional<bool> dynamic;
};

struct SemanticDebugPointer
{
	enum class Class
	{
		Region,
		Group,
		Unknown
	};

	enum class Location
	{
		Stack,
		Storage,
		Transient,
		Memory,
		Calldata,
		Returndata,
		Code,
		Unknown
	};

	Class pointerClass = Class::Unknown;
	std::optional<Location> location;
	std::optional<std::string> name;
	std::optional<std::string> slot;
	std::optional<std::string> offset;
	std::optional<std::string> length;
	std::vector<SemanticDebugPointer> group;
};

struct SemanticDebugVariable
{
	std::string name;
	std::optional<int64_t> declarationAstID;
	std::optional<SourceLocation> declarationLocation;
	std::optional<std::string> typeID;
	std::optional<SemanticDebugType> ethdebugType;
	std::optional<SemanticDebugVariableLocation> location;
	std::optional<SemanticDebugPointer> ethdebugPointer;
};

struct SemanticDebugData
{
	using ConstPtr = std::shared_ptr<SemanticDebugData const>;

	std::optional<int64_t> lexicalScopeID;
	std::vector<SemanticDebugVariable> variableDefinitions = {};
};

} // namespace solidity::langutil
