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

struct SemanticDebugVariable
{
	std::string name;
	std::optional<int64_t> declarationAstID;
	std::optional<SourceLocation> declarationLocation;
	std::optional<std::string> typeID;
	std::optional<SemanticDebugVariableLocation> location;
};

struct SemanticDebugData
{
	using ConstPtr = std::shared_ptr<SemanticDebugData const>;

	std::optional<int64_t> lexicalScopeID;
	std::vector<SemanticDebugVariable> variableDefinitions;
};

} // namespace solidity::langutil
