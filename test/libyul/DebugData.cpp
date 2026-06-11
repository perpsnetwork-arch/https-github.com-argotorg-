/*
	This file is part of solidity.

	solidity is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	solidity is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERMERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with solidity.  If not, see <http://www.gnu.org/licenses/>.
*/
// SPDX-License-Identifier: GPL-3.0

#include <test/Common.h>

#include <liblangutil/DebugInfoSelection.h>
#include <liblangutil/SemanticDebugData.h>
#include <liblangutil/SemanticDebugDataTable.h>
#include <libsolidity/interface/OptimiserSettings.h>
#include <libyul/AST.h>
#include <libyul/Object.h>
#include <libyul/YulStack.h>

#include <boost/test/unit_test.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace solidity;
using namespace solidity::frontend;
using namespace solidity::langutil;

namespace solidity::yul::test
{

namespace
{

FunctionDefinition* findFunctionDefinition(Block& _block)
{
	for (Statement& statement: _block.statements)
		if (auto* functionDefinition = std::get_if<FunctionDefinition>(&statement))
			return functionDefinition;
	return nullptr;
}

FunctionDefinition const* findFunctionDefinition(Block const& _block)
{
	for (Statement const& statement: _block.statements)
		if (auto const* functionDefinition = std::get_if<FunctionDefinition>(&statement))
			return functionDefinition;
	return nullptr;
}

SemanticDebugPointer stackPointer(std::string _name)
{
	SemanticDebugPointer pointer;
	pointer.pointerClass = SemanticDebugPointer::Class::Region;
	pointer.location = SemanticDebugPointer::Location::Stack;
	pointer.name = _name;
	pointer.slot = std::move(_name);
	return pointer;
}

SemanticDebugDataTable stackVariableTable(int64_t _astID, std::string _name, std::string _slot)
{
	SemanticDebugVariable variable;
	variable.name = std::move(_name);
	variable.location = SemanticDebugVariableLocation{
		.kind = SemanticDebugVariableLocation::Kind::Stack,
		.pointerID = _slot
	};
	variable.ethdebugPointer = stackPointer(std::move(_slot));

	SemanticDebugData data;
	data.lexicalScopeID = _astID;
	data.variableDefinitions.emplace_back(std::move(variable));

	SemanticDebugDataTable table;
	table.set(_astID, std::make_shared<SemanticDebugData const>(std::move(data)));
	return table;
}

void checkStackVariableSurvived(FunctionDefinition const& _function, std::string const& _slot)
{
	BOOST_REQUIRE(_function.debugData);
	BOOST_REQUIRE(_function.debugData->semanticDebugData);
	SemanticDebugData const& data = *_function.debugData->semanticDebugData;
	BOOST_REQUIRE_EQUAL(data.variableDefinitions.size(), 1);
	SemanticDebugVariable const& variable = data.variableDefinitions.front();
	BOOST_REQUIRE(variable.location);
	BOOST_CHECK(variable.location->kind == SemanticDebugVariableLocation::Kind::Stack);
	BOOST_REQUIRE(variable.location->pointerID);
	BOOST_CHECK_EQUAL(*variable.location->pointerID, _slot);
	BOOST_REQUIRE(variable.ethdebugPointer);
}

void checkStackVariableOptimizedOut(FunctionDefinition const& _function)
{
	BOOST_REQUIRE(_function.debugData);
	BOOST_REQUIRE(_function.debugData->semanticDebugData);
	SemanticDebugData const& data = *_function.debugData->semanticDebugData;
	BOOST_REQUIRE_EQUAL(data.variableDefinitions.size(), 1);
	SemanticDebugVariable const& variable = data.variableDefinitions.front();
	BOOST_REQUIRE(variable.location);
	BOOST_CHECK(variable.location->kind == SemanticDebugVariableLocation::Kind::OptimizedOut);
	BOOST_CHECK(!variable.location->pointerID);
	BOOST_CHECK(!variable.ethdebugPointer);
}

}

BOOST_AUTO_TEST_SUITE(YulDebugDataTest)

BOOST_AUTO_TEST_CASE(semantic_debug_data_survives_reparse_by_ast_id)
{
	OptimiserSettings optimiserSettings = OptimiserSettings::none();
	optimiserSettings.yulOptimiserSteps = "";
	optimiserSettings.yulOptimiserCleanupSteps = "";

	YulStack yulStack(
		solidity::test::CommonOptions::get().evmVersion(),
		optimiserSettings,
		DebugInfoSelection::All()
	);

	BOOST_REQUIRE(yulStack.parseAndAnalyze("source", R"(/// @use-src 0:"source"
	{
		/** @ast-id 23 */
		function f() {
			pop(1)
		}
	})"));

	auto const object = yulStack.parserResult();
	auto& root = const_cast<Block&>(object->code()->root());
	auto* funDef = findFunctionDefinition(root);
	BOOST_REQUIRE(funDef);
	BOOST_REQUIRE(funDef->debugData);
	BOOST_REQUIRE(funDef->debugData->astID);
	BOOST_REQUIRE_EQUAL(*funDef->debugData->astID, 23);

	SemanticDebugData data;
	data.lexicalScopeID = 17;
	auto semanticDebugData = std::make_shared<SemanticDebugData const>(std::move(data));
	funDef->debugData = DebugData::create(
		funDef->debugData->nativeLocation,
		funDef->debugData->originLocation,
		funDef->debugData->astID,
		semanticDebugData
	);

	yulStack.optimize();

	auto const& reparsedRoot = yulStack.parserResult()->code()->root();
	auto const* reparsedFunDef = findFunctionDefinition(reparsedRoot);
	BOOST_REQUIRE(reparsedFunDef);
	BOOST_REQUIRE(reparsedFunDef->debugData);
	BOOST_REQUIRE(reparsedFunDef->debugData->astID);
	BOOST_CHECK_EQUAL(*reparsedFunDef->debugData->astID, 23);
	BOOST_REQUIRE(reparsedFunDef->debugData->semanticDebugData);
	BOOST_CHECK(reparsedFunDef->debugData->semanticDebugData == semanticDebugData);
}

BOOST_AUTO_TEST_CASE(reparse_marks_missing_stack_locations_optimized_out)
{
	OptimiserSettings optimiserSettings = OptimiserSettings::none();
	optimiserSettings.yulOptimiserSteps = "";
	optimiserSettings.yulOptimiserCleanupSteps = "";

	YulStack yulStack(
		solidity::test::CommonOptions::get().evmVersion(),
		optimiserSettings,
		DebugInfoSelection::All()
	);

	BOOST_REQUIRE(yulStack.parseAndAnalyze("source", R"(/// @use-src 0:"source"
	{
		/** @ast-id 23 */
		function f() {
			pop(1)
		}
	})"));

	auto const object = yulStack.parserResult();
	auto& root = const_cast<Block&>(object->code()->root());
	auto* funDef = findFunctionDefinition(root);
	BOOST_REQUIRE(funDef);
	BOOST_REQUIRE(funDef->debugData);
	BOOST_REQUIRE(funDef->debugData->astID);

	SemanticDebugVariable variable;
	variable.name = "value";
	variable.location = SemanticDebugVariableLocation{
		.kind = SemanticDebugVariableLocation::Kind::Stack,
		.pointerID = "missing_slot"
	};
	variable.ethdebugPointer = stackPointer("missing_slot");

	SemanticDebugData data;
	data.lexicalScopeID = 17;
	data.variableDefinitions.emplace_back(std::move(variable));
	auto semanticDebugData = std::make_shared<SemanticDebugData const>(std::move(data));
	funDef->debugData = DebugData::create(
		funDef->debugData->nativeLocation,
		funDef->debugData->originLocation,
		funDef->debugData->astID,
		semanticDebugData
	);

	yulStack.optimize();

	auto const& reparsedRoot = yulStack.parserResult()->code()->root();
	auto const* reparsedFunDef = findFunctionDefinition(reparsedRoot);
	BOOST_REQUIRE(reparsedFunDef);
	BOOST_REQUIRE(reparsedFunDef->debugData);
	BOOST_REQUIRE(reparsedFunDef->debugData->semanticDebugData);
	BOOST_CHECK(reparsedFunDef->debugData->semanticDebugData != semanticDebugData);

	SemanticDebugData const& reparsedDebugData = *reparsedFunDef->debugData->semanticDebugData;
	BOOST_REQUIRE_EQUAL(reparsedDebugData.variableDefinitions.size(), 1);
	SemanticDebugVariable const& reparsedVariable = reparsedDebugData.variableDefinitions.front();
	BOOST_REQUIRE(reparsedVariable.location);
	BOOST_CHECK(reparsedVariable.location->kind == SemanticDebugVariableLocation::Kind::OptimizedOut);
	BOOST_CHECK(!reparsedVariable.location->pointerID);
	BOOST_CHECK(!reparsedVariable.ethdebugPointer);
}

BOOST_AUTO_TEST_CASE(attach_marks_missing_stack_locations_optimized_out)
{
	OptimiserSettings optimiserSettings = OptimiserSettings::none();
	optimiserSettings.yulOptimiserSteps = "";
	optimiserSettings.yulOptimiserCleanupSteps = "";

	YulStack yulStack(
		solidity::test::CommonOptions::get().evmVersion(),
		optimiserSettings,
		DebugInfoSelection::All()
	);

	BOOST_REQUIRE(yulStack.parseAndAnalyze("source", R"(/// @use-src 0:"source"
	{
		/** @ast-id 23 */
		function f() {
			pop(1)
		}
	})"));

	// No optimization or reparse involved: attaching to IR whose stack slots are
	// already gone must mark the variable OptimizedOut right away.
	yulStack.attachSemanticDebugData(stackVariableTable(23, "value", "missing_slot"));

	auto const* funDef = findFunctionDefinition(yulStack.parserResult()->code()->root());
	BOOST_REQUIRE(funDef);
	checkStackVariableOptimizedOut(*funDef);
}

BOOST_AUTO_TEST_CASE(stack_location_survival_is_scoped_per_object)
{
	OptimiserSettings optimiserSettings = OptimiserSettings::none();
	optimiserSettings.yulOptimiserSteps = "";
	optimiserSettings.yulOptimiserCleanupSteps = "";

	YulStack yulStack(
		solidity::test::CommonOptions::get().evmVersion(),
		optimiserSettings,
		DebugInfoSelection::All()
	);

	BOOST_REQUIRE(yulStack.parseAndAnalyze("source", R"(/// @use-src 0:"source"
	object "a" {
		code {
			/** @ast-id 23 */
			function f() {
				let var_x := 1
				pop(var_x)
			}
			f()
		}
		/// @use-src 0:"source"
		object "a_deployed" {
			code {
				/** @ast-id 23 */
				function f() {
					pop(1)
				}
				f()
			}
		}
	})"));

	yulStack.attachSemanticDebugData(stackVariableTable(23, "x", "var_x"));

	auto const object = yulStack.parserResult();
	auto const* creationFunDef = findFunctionDefinition(object->code()->root());
	BOOST_REQUIRE(creationFunDef);
	checkStackVariableSurvived(*creationFunDef, "var_x");

	BOOST_REQUIRE_EQUAL(object->subObjects.size(), 1);
	auto const* deployedObject = dynamic_cast<Object const*>(object->subObjects.front().get());
	BOOST_REQUIRE(deployedObject);
	auto const* deployedFunDef = findFunctionDefinition(deployedObject->code()->root());
	BOOST_REQUIRE(deployedFunDef);
	// The slot only survives in the creation code, so the deployed code must not
	// report a stale stack location for it.
	checkStackVariableOptimizedOut(*deployedFunDef);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace solidity::yul::test
