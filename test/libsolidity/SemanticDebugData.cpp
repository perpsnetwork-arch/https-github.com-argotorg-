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

#include <test/libsolidity/AnalysisFramework.h>

#include <libsolidity/ast/AST.h>
#include <libsolidity/codegen/ir/SemanticDebugDataBuilder.h>

#include <liblangutil/SemanticDebugData.h>

#include <boost/test/unit_test.hpp>

#include <string>

using namespace solidity;
using namespace solidity::frontend;
using namespace solidity::frontend::test;
using namespace solidity::langutil;

namespace
{

std::string stackPointer(VariableDeclaration const& _variable)
{
	return "var_" + _variable.name() + "_" + std::to_string(_variable.id());
}

}

class SemanticDebugDataFixture: public AnalysisFramework
{
};

BOOST_FIXTURE_TEST_SUITE(SemanticDebugDataTest, SemanticDebugDataFixture)

BOOST_AUTO_TEST_CASE(function_parameters_and_return_variables)
{
	BOOST_REQUIRE(runFramework(R"(
		contract C {
			function f(uint256 value) public pure returns (uint256 result) {
				return value;
			}
		}
	)", PipelineStage::Analysis));

	ContractDefinition const* contract = retrieveContractByName(compiler().ast(""), "C");
	BOOST_REQUIRE(contract);
	FunctionDefinition const* function = nullptr;
	for (FunctionDefinition const* candidate: contract->definedFunctions())
		if (candidate->name() == "f")
		{
			function = candidate;
			break;
		}
	BOOST_REQUIRE(function);
	BOOST_REQUIRE_EQUAL(function->parameters().size(), 1);
	BOOST_REQUIRE_EQUAL(function->returnParameters().size(), 1);

	VariableDeclaration const& parameter = *function->parameters().front();
	VariableDeclaration const& returnVariable = *function->returnParameters().front();

	SemanticDebugDataTable table = buildSemanticDebugDataTable(*contract);
	SemanticDebugData::ConstPtr data = table.find(function->id());
	BOOST_REQUIRE(data);
	BOOST_REQUIRE(data->lexicalScopeID);
	BOOST_CHECK_EQUAL(*data->lexicalScopeID, function->id());
	BOOST_REQUIRE_EQUAL(data->variableDefinitions.size(), 2);

	SemanticDebugVariable const& parameterDebugData = data->variableDefinitions.at(0);
	BOOST_CHECK_EQUAL(parameterDebugData.name, "value");
	BOOST_REQUIRE(parameterDebugData.declarationAstID);
	BOOST_CHECK_EQUAL(*parameterDebugData.declarationAstID, parameter.id());
	BOOST_REQUIRE(parameterDebugData.declarationLocation);
	BOOST_REQUIRE(parameterDebugData.typeID);
	BOOST_CHECK_EQUAL(*parameterDebugData.typeID, "t_uint256");
	BOOST_REQUIRE(parameterDebugData.location);
	BOOST_CHECK(parameterDebugData.location->kind == SemanticDebugVariableLocation::Kind::Stack);
	BOOST_REQUIRE(parameterDebugData.location->pointerID);
	BOOST_CHECK_EQUAL(*parameterDebugData.location->pointerID, stackPointer(parameter));

	SemanticDebugVariable const& returnDebugData = data->variableDefinitions.at(1);
	BOOST_CHECK_EQUAL(returnDebugData.name, "result");
	BOOST_REQUIRE(returnDebugData.declarationAstID);
	BOOST_CHECK_EQUAL(*returnDebugData.declarationAstID, returnVariable.id());
	BOOST_REQUIRE(returnDebugData.typeID);
	BOOST_CHECK_EQUAL(*returnDebugData.typeID, "t_uint256");
	BOOST_REQUIRE(returnDebugData.location);
	BOOST_CHECK(returnDebugData.location->kind == SemanticDebugVariableLocation::Kind::Stack);
	BOOST_REQUIRE(returnDebugData.location->pointerID);
	BOOST_CHECK_EQUAL(*returnDebugData.location->pointerID, stackPointer(returnVariable));
}

BOOST_AUTO_TEST_SUITE_END()
