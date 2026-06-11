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

#include <liblangutil/DebugData.h>
#include <liblangutil/SemanticDebugDataTable.h>

#include <boost/test/unit_test.hpp>

#include <memory>
#include <optional>
#include <string>

namespace solidity::langutil::test
{

BOOST_AUTO_TEST_SUITE(DebugDataTest)

BOOST_AUTO_TEST_CASE(carries_semantic_debug_data)
{
	SemanticDebugPointer ethdebugPointer;
	ethdebugPointer.pointerClass = SemanticDebugPointer::Class::Region;
	ethdebugPointer.location = SemanticDebugPointer::Location::Stack;
	ethdebugPointer.name = "value";
	ethdebugPointer.slot = "pointer:value";

	// NOTE: Built imperatively instead of with nested designated initializers,
	// which crash MSVC with an internal compiler error.
	SemanticDebugType ethdebugType;
	ethdebugType.typeClass = SemanticDebugType::Class::Elementary;
	ethdebugType.kind = SemanticDebugType::Kind::Uint;
	ethdebugType.bits = 256;

	SemanticDebugVariableLocation location;
	location.kind = SemanticDebugVariableLocation::Kind::Stack;
	location.pointerID = "pointer:value";

	SemanticDebugVariable variable;
	variable.name = "value";
	variable.declarationAstID = 23;
	variable.declarationLocation = SourceLocation{1, 6, std::make_shared<std::string>("input.sol")};
	variable.typeID = "type:uint256";
	variable.ethdebugType = ethdebugType;
	variable.location = location;
	variable.ethdebugPointer = ethdebugPointer;

	SemanticDebugData data;
	data.lexicalScopeID = 17;
	data.variableDefinitions.emplace_back(std::move(variable));
	auto semanticDebugData = std::make_shared<SemanticDebugData const>(std::move(data));

	auto debugData = DebugData::create(
		SourceLocation{},
		SourceLocation{},
		23,
		semanticDebugData
	);

	BOOST_REQUIRE(debugData->semanticDebugData);
	BOOST_REQUIRE(debugData->semanticDebugData->lexicalScopeID);
	BOOST_CHECK_EQUAL(*debugData->semanticDebugData->lexicalScopeID, 17);
	BOOST_REQUIRE_EQUAL(debugData->semanticDebugData->variableDefinitions.size(), 1);
	BOOST_CHECK_EQUAL(debugData->semanticDebugData->variableDefinitions.front().name, "value");
	BOOST_REQUIRE(debugData->semanticDebugData->variableDefinitions.front().typeID);
	BOOST_CHECK_EQUAL(*debugData->semanticDebugData->variableDefinitions.front().typeID, "type:uint256");
	BOOST_REQUIRE(debugData->semanticDebugData->variableDefinitions.front().ethdebugType);
	BOOST_CHECK(debugData->semanticDebugData->variableDefinitions.front().ethdebugType->typeClass == SemanticDebugType::Class::Elementary);
	BOOST_CHECK(debugData->semanticDebugData->variableDefinitions.front().ethdebugType->kind == SemanticDebugType::Kind::Uint);
	BOOST_REQUIRE(debugData->semanticDebugData->variableDefinitions.front().ethdebugType->bits);
	BOOST_CHECK_EQUAL(*debugData->semanticDebugData->variableDefinitions.front().ethdebugType->bits, 256);
	BOOST_REQUIRE(debugData->semanticDebugData->variableDefinitions.front().location);
	BOOST_CHECK(debugData->semanticDebugData->variableDefinitions.front().location->kind == SemanticDebugVariableLocation::Kind::Stack);
	BOOST_REQUIRE(debugData->semanticDebugData->variableDefinitions.front().location->pointerID);
	BOOST_CHECK_EQUAL(*debugData->semanticDebugData->variableDefinitions.front().location->pointerID, "pointer:value");
	BOOST_REQUIRE(debugData->semanticDebugData->variableDefinitions.front().ethdebugPointer);
	BOOST_CHECK(debugData->semanticDebugData->variableDefinitions.front().ethdebugPointer->pointerClass == SemanticDebugPointer::Class::Region);
	BOOST_REQUIRE(debugData->semanticDebugData->variableDefinitions.front().ethdebugPointer->location);
	BOOST_CHECK(*debugData->semanticDebugData->variableDefinitions.front().ethdebugPointer->location == SemanticDebugPointer::Location::Stack);
	BOOST_REQUIRE(debugData->semanticDebugData->variableDefinitions.front().ethdebugPointer->name);
	BOOST_CHECK_EQUAL(*debugData->semanticDebugData->variableDefinitions.front().ethdebugPointer->name, "value");
	BOOST_REQUIRE(debugData->semanticDebugData->variableDefinitions.front().ethdebugPointer->slot);
	BOOST_CHECK_EQUAL(*debugData->semanticDebugData->variableDefinitions.front().ethdebugPointer->slot, "pointer:value");
}

BOOST_AUTO_TEST_CASE(semantic_debug_data_table_uses_ast_id)
{
	SemanticDebugData data;
	data.lexicalScopeID = 17;
	auto semanticDebugData = std::make_shared<SemanticDebugData const>(std::move(data));

	SemanticDebugDataTable table;
	BOOST_CHECK(table.empty());

	table.set(23, semanticDebugData);

	BOOST_CHECK(!table.empty());
	BOOST_CHECK(table.find(23) == semanticDebugData);
	BOOST_CHECK(!table.find(24));
	BOOST_CHECK(!table.find(std::nullopt));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace solidity::langutil::test
