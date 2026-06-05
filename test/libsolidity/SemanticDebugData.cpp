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
#include <test/Common.h>

#include <libsolidity/ast/AST.h>
#include <libsolidity/codegen/ir/SemanticDebugDataBuilder.h>
#include <libsolidity/interface/OptimiserSettings.h>

#include <liblangutil/DebugInfoSelection.h>
#include <liblangutil/SemanticDebugData.h>
#include <libyul/AST.h>
#include <libyul/Object.h>
#include <libyul/YulStack.h>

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

FunctionDefinition const* findFunction(ContractDefinition const& _contract, std::string_view _name)
{
	for (FunctionDefinition const* candidate: _contract.definedFunctions())
		if (candidate->name() == _name)
			return candidate;
	return nullptr;
}

SemanticDebugData::ConstPtr findSemanticDebugData(langutil::DebugData::ConstPtr const& _debugData, int64_t _astID)
{
	if (
		_debugData &&
		_debugData->astID &&
		*_debugData->astID == _astID &&
		_debugData->semanticDebugData
	)
		return _debugData->semanticDebugData;

	return nullptr;
}

SemanticDebugData::ConstPtr findSemanticDebugData(yul::Block const& _block, int64_t _astID);

SemanticDebugData::ConstPtr findSemanticDebugData(yul::FunctionDefinition const& _function, int64_t _astID)
{
	if (SemanticDebugData::ConstPtr result = findSemanticDebugData(_function.debugData, _astID))
		return result;
	return findSemanticDebugData(_function.body, _astID);
}

SemanticDebugData::ConstPtr findSemanticDebugData(yul::Statement const& _statement, int64_t _astID)
{
	return std::visit([&](auto const& _node) -> SemanticDebugData::ConstPtr {
		if constexpr (std::is_same_v<std::decay_t<decltype(_node)>, yul::FunctionDefinition>)
			return findSemanticDebugData(_node, _astID);
		else if constexpr (std::is_same_v<std::decay_t<decltype(_node)>, yul::Block>)
			return findSemanticDebugData(_node, _astID);
		else
			return findSemanticDebugData(_node.debugData, _astID);
	}, _statement);
}

SemanticDebugData::ConstPtr findSemanticDebugData(yul::Block const& _block, int64_t _astID)
{
	if (SemanticDebugData::ConstPtr result = findSemanticDebugData(_block.debugData, _astID))
		return result;
	for (yul::Statement const& statement: _block.statements)
		if (SemanticDebugData::ConstPtr result = findSemanticDebugData(statement, _astID))
			return result;
	return nullptr;
}

SemanticDebugData::ConstPtr findSemanticDebugData(yul::Object const& _object, int64_t _astID)
{
	if (_object.hasCode())
		if (SemanticDebugData::ConstPtr result = findSemanticDebugData(_object.code()->root(), _astID))
			return result;

	for (std::shared_ptr<yul::ObjectNode> const& subObject: _object.subObjects)
		if (auto const* object = dynamic_cast<yul::Object const*>(subObject.get()))
			if (SemanticDebugData::ConstPtr result = findSemanticDebugData(*object, _astID))
				return result;

	return nullptr;
}

void checkFunctionVariableDebugData(
	SemanticDebugData const& _data,
	FunctionDefinition const& _function,
	VariableDeclaration const& _parameter,
	VariableDeclaration const& _returnVariable
)
{
	BOOST_REQUIRE(_data.lexicalScopeID);
	BOOST_CHECK_EQUAL(*_data.lexicalScopeID, _function.id());
	BOOST_REQUIRE_EQUAL(_data.variableDefinitions.size(), 2);

	SemanticDebugVariable const& parameterDebugData = _data.variableDefinitions.at(0);
	BOOST_CHECK_EQUAL(parameterDebugData.name, "value");
	BOOST_REQUIRE(parameterDebugData.declarationAstID);
	BOOST_CHECK_EQUAL(*parameterDebugData.declarationAstID, _parameter.id());
	BOOST_REQUIRE(parameterDebugData.declarationLocation);
	BOOST_REQUIRE(parameterDebugData.typeID);
	BOOST_CHECK_EQUAL(*parameterDebugData.typeID, "t_uint256");
	BOOST_REQUIRE(parameterDebugData.location);
	BOOST_CHECK(parameterDebugData.location->kind == SemanticDebugVariableLocation::Kind::Stack);
	BOOST_REQUIRE(parameterDebugData.location->pointerID);
	BOOST_CHECK_EQUAL(*parameterDebugData.location->pointerID, stackPointer(_parameter));

	SemanticDebugVariable const& returnDebugData = _data.variableDefinitions.at(1);
	BOOST_CHECK_EQUAL(returnDebugData.name, "result");
	BOOST_REQUIRE(returnDebugData.declarationAstID);
	BOOST_CHECK_EQUAL(*returnDebugData.declarationAstID, _returnVariable.id());
	BOOST_REQUIRE(returnDebugData.typeID);
	BOOST_CHECK_EQUAL(*returnDebugData.typeID, "t_uint256");
	BOOST_REQUIRE(returnDebugData.location);
	BOOST_CHECK(returnDebugData.location->kind == SemanticDebugVariableLocation::Kind::Stack);
	BOOST_REQUIRE(returnDebugData.location->pointerID);
	BOOST_CHECK_EQUAL(*returnDebugData.location->pointerID, stackPointer(_returnVariable));
}

}

class SemanticDebugDataFixture: public AnalysisFramework
{
	void setupCompiler(CompilerStack& _compiler) override
	{
		AnalysisFramework::setupCompiler(_compiler);
		_compiler.setViaIR(true);
		_compiler.setOptimiserSettings(OptimiserSettings::none());
		DebugInfoSelection selection = DebugInfoSelection::Default();
		selection.enable("ast-id");
		_compiler.selectDebugInfo(selection);
	}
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
	FunctionDefinition const* function = findFunction(*contract, "f");
	BOOST_REQUIRE(function);
	BOOST_REQUIRE_EQUAL(function->parameters().size(), 1);
	BOOST_REQUIRE_EQUAL(function->returnParameters().size(), 1);

	VariableDeclaration const& parameter = *function->parameters().front();
	VariableDeclaration const& returnVariable = *function->returnParameters().front();

	SemanticDebugDataTable table = buildSemanticDebugDataTable(*contract);
	SemanticDebugData::ConstPtr data = table.find(function->id());
	BOOST_REQUIRE(data);
	checkFunctionVariableDebugData(*data, *function, parameter, returnVariable);
}

BOOST_AUTO_TEST_CASE(function_variable_metadata_survives_generated_yul_reparse)
{
	BOOST_REQUIRE(runFramework(R"(
		contract C {
			function f(uint256 value) public pure returns (uint256 result) {
				return value;
			}
		}
	)", PipelineStage::Compilation));

	ContractDefinition const* contract = retrieveContractByName(compiler().ast(""), "C");
	BOOST_REQUIRE(contract);
	FunctionDefinition const* function = findFunction(*contract, "f");
	BOOST_REQUIRE(function);
	BOOST_REQUIRE_EQUAL(function->parameters().size(), 1);
	BOOST_REQUIRE_EQUAL(function->returnParameters().size(), 1);

	VariableDeclaration const& parameter = *function->parameters().front();
	VariableDeclaration const& returnVariable = *function->returnParameters().front();
	SemanticDebugDataTable table = buildSemanticDebugDataTable(*contract);

	std::optional<std::string> const& yulIR = compiler().yulIR("C");
	BOOST_REQUIRE(yulIR);

	OptimiserSettings optimiserSettings = OptimiserSettings::none();
	optimiserSettings.yulOptimiserSteps = "";
	optimiserSettings.yulOptimiserCleanupSteps = "";
	yul::YulStack yulStack(
		solidity::test::CommonOptions::get().evmVersion(),
		optimiserSettings,
		DebugInfoSelection::All(),
		&compiler()
	);
	BOOST_REQUIRE(yulStack.parseAndAnalyze("", *yulIR));

	yulStack.attachSemanticDebugData(table);
	SemanticDebugData::ConstPtr attachedData = findSemanticDebugData(*yulStack.parserResult(), function->id());
	BOOST_REQUIRE(attachedData);
	checkFunctionVariableDebugData(*attachedData, *function, parameter, returnVariable);

	yulStack.optimize();

	SemanticDebugData::ConstPtr reparsedData = findSemanticDebugData(*yulStack.parserResult(), function->id());
	BOOST_REQUIRE(reparsedData);
	BOOST_CHECK(reparsedData == attachedData);
	checkFunctionVariableDebugData(*reparsedData, *function, parameter, returnVariable);
}

BOOST_AUTO_TEST_SUITE_END()
