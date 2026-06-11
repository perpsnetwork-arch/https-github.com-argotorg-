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
#include <libsolidity/codegen/ir/IRVariable.h>
#include <libsolidity/codegen/ir/SemanticDebugDataBuilder.h>
#include <libsolidity/interface/OptimiserSettings.h>

#include <liblangutil/DebugInfoSelection.h>
#include <liblangutil/SemanticDebugData.h>
#include <libyul/AST.h>
#include <libyul/Object.h>
#include <libyul/YulStack.h>

#include <boost/test/unit_test.hpp>

#include <string>
#include <string_view>
#include <optional>
#include <vector>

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

std::string storagePointer(ContractDefinition const& _contract, SemanticDebugVariable const& _variable)
{
	BOOST_REQUIRE(_variable.declarationAstID);
	return "storage_" + std::to_string(_contract.id()) + "_" + std::to_string(*_variable.declarationAstID);
}

FunctionDefinition const* findFunction(ContractDefinition const& _contract, std::string_view _name)
{
	for (FunctionDefinition const* candidate: _contract.definedFunctions())
		if (candidate->name() == _name)
			return candidate;
	return nullptr;
}

ModifierDefinition const* findModifier(ContractDefinition const& _contract, std::string_view _name)
{
	for (ModifierDefinition const* candidate: _contract.functionModifiers())
		if (candidate->name() == _name)
			return candidate;
	return nullptr;
}

SemanticDebugVariable const* findVariableByName(SemanticDebugData const& _data, std::string_view _name)
{
	for (SemanticDebugVariable const& variable: _data.variableDefinitions)
		if (variable.name == _name)
			return &variable;

	return nullptr;
}

std::vector<std::string> stackSlots(VariableDeclaration const& _variable)
{
	return IRVariable(_variable).stackSlots();
}

void checkStackPointer(
	SemanticDebugPointer const& _pointer,
	std::string_view _name,
	std::vector<std::string> const& _stackSlots
)
{
	BOOST_REQUIRE(!_stackSlots.empty());

	if (_stackSlots.size() == 1)
	{
		BOOST_CHECK(_pointer.pointerClass == SemanticDebugPointer::Class::Region);
		BOOST_REQUIRE(_pointer.location);
		BOOST_CHECK(*_pointer.location == SemanticDebugPointer::Location::Stack);
		BOOST_REQUIRE(_pointer.name);
		BOOST_CHECK_EQUAL(*_pointer.name, std::string(_name));
		BOOST_REQUIRE(_pointer.slot);
		BOOST_CHECK_EQUAL(*_pointer.slot, _stackSlots.front());
		BOOST_CHECK(_pointer.group.empty());
		return;
	}

	BOOST_CHECK(_pointer.pointerClass == SemanticDebugPointer::Class::Group);
	BOOST_REQUIRE(_pointer.name);
	BOOST_CHECK_EQUAL(*_pointer.name, std::string(_name));
	BOOST_REQUIRE_EQUAL(_pointer.group.size(), _stackSlots.size());
	for (size_t slotIndex = 0; slotIndex < _stackSlots.size(); ++slotIndex)
	{
		SemanticDebugPointer const& stackPointer = _pointer.group.at(slotIndex);
		BOOST_CHECK(stackPointer.pointerClass == SemanticDebugPointer::Class::Region);
		BOOST_REQUIRE(stackPointer.location);
		BOOST_CHECK(*stackPointer.location == SemanticDebugPointer::Location::Stack);
		BOOST_REQUIRE(stackPointer.name);
		BOOST_CHECK_EQUAL(*stackPointer.name, _stackSlots.at(slotIndex));
		BOOST_REQUIRE(stackPointer.slot);
		BOOST_CHECK_EQUAL(*stackPointer.slot, _stackSlots.at(slotIndex));
	}
}

void checkStoragePointer(
	SemanticDebugVariable const& _variable,
	ContractDefinition const& _contract,
	std::string_view _slot,
	std::optional<std::string_view> _offset,
	std::optional<std::string_view> _length
)
{
	BOOST_REQUIRE(_variable.location);
	BOOST_CHECK(_variable.location->kind == SemanticDebugVariableLocation::Kind::Storage);
	BOOST_REQUIRE(_variable.location->pointerID);
	BOOST_CHECK_EQUAL(*_variable.location->pointerID, storagePointer(_contract, _variable));

	BOOST_REQUIRE(_variable.ethdebugPointer);
	SemanticDebugPointer const& pointer = *_variable.ethdebugPointer;
	BOOST_CHECK(pointer.pointerClass == SemanticDebugPointer::Class::Region);
	BOOST_REQUIRE(pointer.location);
	BOOST_CHECK(*pointer.location == SemanticDebugPointer::Location::Storage);
	BOOST_REQUIRE(pointer.name);
	BOOST_CHECK_EQUAL(*pointer.name, _variable.name);
	BOOST_REQUIRE(pointer.slot);
	BOOST_CHECK_EQUAL(*pointer.slot, std::string(_slot));

	if (_offset)
	{
		BOOST_REQUIRE(pointer.offset);
		BOOST_CHECK_EQUAL(*pointer.offset, std::string(*_offset));
	}
	else
		BOOST_CHECK(!pointer.offset);

	if (_length)
	{
		BOOST_REQUIRE(pointer.length);
		BOOST_CHECK_EQUAL(*pointer.length, std::string(*_length));
	}
	else
		BOOST_CHECK(!pointer.length);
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
	VariableDeclaration const& _returnVariable,
	bool _requireInitialStackLocations = true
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
	BOOST_REQUIRE(parameterDebugData.ethdebugType);
	BOOST_CHECK(parameterDebugData.ethdebugType->typeClass == SemanticDebugType::Class::Elementary);
	BOOST_CHECK(parameterDebugData.ethdebugType->kind == SemanticDebugType::Kind::Uint);
	BOOST_REQUIRE(parameterDebugData.ethdebugType->bits);
	BOOST_CHECK_EQUAL(*parameterDebugData.ethdebugType->bits, 256);
	if (_requireInitialStackLocations)
	{
		BOOST_REQUIRE(parameterDebugData.location);
		BOOST_CHECK(parameterDebugData.location->kind == SemanticDebugVariableLocation::Kind::Stack);
		BOOST_REQUIRE(parameterDebugData.location->pointerID);
		BOOST_CHECK_EQUAL(*parameterDebugData.location->pointerID, stackPointer(_parameter));
		BOOST_REQUIRE(parameterDebugData.ethdebugPointer);
		checkStackPointer(*parameterDebugData.ethdebugPointer, "value", stackSlots(_parameter));
	}

	SemanticDebugVariable const& returnDebugData = _data.variableDefinitions.at(1);
	BOOST_CHECK_EQUAL(returnDebugData.name, "result");
	BOOST_REQUIRE(returnDebugData.declarationAstID);
	BOOST_CHECK_EQUAL(*returnDebugData.declarationAstID, _returnVariable.id());
	BOOST_REQUIRE(returnDebugData.typeID);
	BOOST_CHECK_EQUAL(*returnDebugData.typeID, "t_uint256");
	BOOST_REQUIRE(returnDebugData.ethdebugType);
	BOOST_CHECK(returnDebugData.ethdebugType->typeClass == SemanticDebugType::Class::Elementary);
	BOOST_CHECK(returnDebugData.ethdebugType->kind == SemanticDebugType::Kind::Uint);
	BOOST_REQUIRE(returnDebugData.ethdebugType->bits);
	BOOST_CHECK_EQUAL(*returnDebugData.ethdebugType->bits, 256);
	if (_requireInitialStackLocations)
	{
		BOOST_REQUIRE(returnDebugData.location);
		BOOST_CHECK(returnDebugData.location->kind == SemanticDebugVariableLocation::Kind::Stack);
		BOOST_REQUIRE(returnDebugData.location->pointerID);
		BOOST_CHECK_EQUAL(*returnDebugData.location->pointerID, stackPointer(_returnVariable));
		BOOST_REQUIRE(returnDebugData.ethdebugPointer);
		checkStackPointer(*returnDebugData.ethdebugPointer, "result", stackSlots(_returnVariable));
	}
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

class EthdebugOnlySemanticDebugDataFixture: public AnalysisFramework
{
	void setupCompiler(CompilerStack& _compiler) override
	{
		AnalysisFramework::setupCompiler(_compiler);
		_compiler.setViaIR(true);
		_compiler.setOptimiserSettings(OptimiserSettings::none());
		DebugInfoSelection selection = DebugInfoSelection::None();
		selection.enable("ethdebug");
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

BOOST_AUTO_TEST_CASE(modifier_parameters_have_semantic_metadata)
{
	BOOST_REQUIRE(runFramework(R"(
		contract C {
			modifier guarded(uint256 guard) {
				_;
			}

			function f(uint256 value) public guarded(value) returns (uint256 result) {
				return value;
			}
		}
	)", PipelineStage::Analysis));

	ContractDefinition const* contract = retrieveContractByName(compiler().ast(""), "C");
	BOOST_REQUIRE(contract);
	ModifierDefinition const* modifier = findModifier(*contract, "guarded");
	BOOST_REQUIRE(modifier);
	BOOST_REQUIRE_EQUAL(modifier->parameters().size(), 1);

	VariableDeclaration const& parameter = *modifier->parameters().front();

	SemanticDebugDataTable table = buildSemanticDebugDataTable(*contract);
	SemanticDebugData::ConstPtr data = table.find(modifier->id());
	BOOST_REQUIRE(data);
	BOOST_REQUIRE(data->lexicalScopeID);
	BOOST_CHECK_EQUAL(*data->lexicalScopeID, modifier->id());
	BOOST_REQUIRE_EQUAL(data->variableDefinitions.size(), 1);

	SemanticDebugVariable const& parameterDebugData = data->variableDefinitions.front();
	BOOST_CHECK_EQUAL(parameterDebugData.name, "guard");
	BOOST_REQUIRE(parameterDebugData.declarationAstID);
	BOOST_CHECK_EQUAL(*parameterDebugData.declarationAstID, parameter.id());
	BOOST_REQUIRE(parameterDebugData.typeID);
	BOOST_CHECK_EQUAL(*parameterDebugData.typeID, "t_uint256");
	BOOST_REQUIRE(parameterDebugData.location);
	BOOST_CHECK(parameterDebugData.location->kind == SemanticDebugVariableLocation::Kind::Stack);
	BOOST_REQUIRE(parameterDebugData.location->pointerID);
	BOOST_CHECK_EQUAL(*parameterDebugData.location->pointerID, stackPointer(parameter));
	BOOST_REQUIRE(parameterDebugData.ethdebugPointer);
	checkStackPointer(*parameterDebugData.ethdebugPointer, "guard", stackSlots(parameter));
}

BOOST_AUTO_TEST_CASE(function_variables_include_ethdebug_type_descriptors)
{
	BOOST_REQUIRE(runFramework(R"(
		contract C {
			function f(
				uint256 amount,
				int128 signedAmount,
				bool enabled,
				bytes16 tag,
				bytes memory payload,
				string memory label,
				uint256[] memory values,
				address payable recipient
			) public pure returns (bool ok) {
				ok = enabled;
			}
		}
	)", PipelineStage::Analysis));

	ContractDefinition const* contract = retrieveContractByName(compiler().ast(""), "C");
	BOOST_REQUIRE(contract);
	FunctionDefinition const* function = findFunction(*contract, "f");
	BOOST_REQUIRE(function);

	SemanticDebugDataTable table = buildSemanticDebugDataTable(*contract);
	SemanticDebugData::ConstPtr data = table.find(function->id());
	BOOST_REQUIRE(data);
	BOOST_REQUIRE_EQUAL(data->variableDefinitions.size(), 9);

	SemanticDebugVariable const* amount = findVariableByName(*data, "amount");
	BOOST_REQUIRE(amount);
	BOOST_REQUIRE(amount->ethdebugType);
	BOOST_CHECK(amount->ethdebugType->typeClass == SemanticDebugType::Class::Elementary);
	BOOST_CHECK(amount->ethdebugType->kind == SemanticDebugType::Kind::Uint);
	BOOST_REQUIRE(amount->ethdebugType->bits);
	BOOST_CHECK_EQUAL(*amount->ethdebugType->bits, 256);

	SemanticDebugVariable const* signedAmount = findVariableByName(*data, "signedAmount");
	BOOST_REQUIRE(signedAmount);
	BOOST_REQUIRE(signedAmount->ethdebugType);
	BOOST_CHECK(signedAmount->ethdebugType->kind == SemanticDebugType::Kind::Int);
	BOOST_REQUIRE(signedAmount->ethdebugType->bits);
	BOOST_CHECK_EQUAL(*signedAmount->ethdebugType->bits, 128);

	SemanticDebugVariable const* enabled = findVariableByName(*data, "enabled");
	BOOST_REQUIRE(enabled);
	BOOST_REQUIRE(enabled->ethdebugType);
	BOOST_CHECK(enabled->ethdebugType->kind == SemanticDebugType::Kind::Bool);

	SemanticDebugVariable const* tag = findVariableByName(*data, "tag");
	BOOST_REQUIRE(tag);
	BOOST_REQUIRE(tag->ethdebugType);
	BOOST_CHECK(tag->ethdebugType->kind == SemanticDebugType::Kind::Bytes);
	BOOST_REQUIRE(tag->ethdebugType->bytes);
	BOOST_CHECK_EQUAL(*tag->ethdebugType->bytes, 16);

	SemanticDebugVariable const* payload = findVariableByName(*data, "payload");
	BOOST_REQUIRE(payload);
	BOOST_REQUIRE(payload->ethdebugType);
	BOOST_CHECK(payload->ethdebugType->typeClass == SemanticDebugType::Class::Elementary);
	BOOST_CHECK(payload->ethdebugType->kind == SemanticDebugType::Kind::Bytes);
	BOOST_REQUIRE(payload->ethdebugType->dataLocation);
	BOOST_CHECK_EQUAL(*payload->ethdebugType->dataLocation, "memory");
	BOOST_REQUIRE(payload->ethdebugType->dynamic);
	BOOST_CHECK(*payload->ethdebugType->dynamic);

	SemanticDebugVariable const* label = findVariableByName(*data, "label");
	BOOST_REQUIRE(label);
	BOOST_REQUIRE(label->ethdebugType);
	BOOST_CHECK(label->ethdebugType->kind == SemanticDebugType::Kind::String);
	BOOST_REQUIRE(label->ethdebugType->dataLocation);
	BOOST_CHECK_EQUAL(*label->ethdebugType->dataLocation, "memory");

	SemanticDebugVariable const* values = findVariableByName(*data, "values");
	BOOST_REQUIRE(values);
	BOOST_REQUIRE(values->ethdebugType);
	BOOST_CHECK(values->ethdebugType->typeClass == SemanticDebugType::Class::Complex);
	BOOST_CHECK(values->ethdebugType->kind == SemanticDebugType::Kind::Array);
	BOOST_REQUIRE(values->ethdebugType->dataLocation);
	BOOST_CHECK_EQUAL(*values->ethdebugType->dataLocation, "memory");
	BOOST_REQUIRE(values->ethdebugType->dynamic);
	BOOST_CHECK(*values->ethdebugType->dynamic);

	SemanticDebugVariable const* recipient = findVariableByName(*data, "recipient");
	BOOST_REQUIRE(recipient);
	BOOST_REQUIRE(recipient->ethdebugType);
	BOOST_CHECK(recipient->ethdebugType->kind == SemanticDebugType::Kind::Address);
	BOOST_REQUIRE(recipient->ethdebugType->payable);
	BOOST_CHECK(*recipient->ethdebugType->payable);

	SemanticDebugVariable const* ok = findVariableByName(*data, "ok");
	BOOST_REQUIRE(ok);
	BOOST_REQUIRE(ok->ethdebugType);
	BOOST_CHECK(ok->ethdebugType->kind == SemanticDebugType::Kind::Bool);
}

BOOST_AUTO_TEST_CASE(function_variables_include_ethdebug_pointer_descriptors)
{
	BOOST_REQUIRE(runFramework(R"(
		contract C {
			function f(uint256 value, bytes calldata payload) external pure returns (uint256 result) {
				result = value + payload.length;
			}
		}
	)", PipelineStage::Analysis));

	ContractDefinition const* contract = retrieveContractByName(compiler().ast(""), "C");
	BOOST_REQUIRE(contract);
	FunctionDefinition const* function = findFunction(*contract, "f");
	BOOST_REQUIRE(function);
	BOOST_REQUIRE_EQUAL(function->parameters().size(), 2);
	BOOST_REQUIRE_EQUAL(function->returnParameters().size(), 1);

	VariableDeclaration const& value = *function->parameters().at(0);
	VariableDeclaration const& payload = *function->parameters().at(1);
	VariableDeclaration const& result = *function->returnParameters().front();

	SemanticDebugDataTable table = buildSemanticDebugDataTable(*contract);
	SemanticDebugData::ConstPtr data = table.find(function->id());
	BOOST_REQUIRE(data);
	BOOST_REQUIRE_EQUAL(data->variableDefinitions.size(), 3);

	SemanticDebugVariable const* valueDebugData = findVariableByName(*data, "value");
	BOOST_REQUIRE(valueDebugData);
	BOOST_REQUIRE(valueDebugData->ethdebugPointer);
	checkStackPointer(*valueDebugData->ethdebugPointer, "value", stackSlots(value));

	std::vector<std::string> payloadStackSlots = stackSlots(payload);
	BOOST_REQUIRE_GT(payloadStackSlots.size(), 1);
	SemanticDebugVariable const* payloadDebugData = findVariableByName(*data, "payload");
	BOOST_REQUIRE(payloadDebugData);
	BOOST_REQUIRE(payloadDebugData->ethdebugPointer);
	checkStackPointer(*payloadDebugData->ethdebugPointer, "payload", payloadStackSlots);

	SemanticDebugVariable const* resultDebugData = findVariableByName(*data, "result");
	BOOST_REQUIRE(resultDebugData);
	BOOST_REQUIRE(resultDebugData->ethdebugPointer);
	checkStackPointer(*resultDebugData->ethdebugPointer, "result", stackSlots(result));
}

BOOST_AUTO_TEST_CASE(state_variables_include_storage_pointer_descriptors)
{
	BOOST_REQUIRE(runFramework(R"(
		contract C {
			uint128 packedA;
			bool packedB;
			uint256 wide;
			uint256 constant ignoredConstant = 1;
			uint256 immutable ignoredImmutable;

			constructor() {
				ignoredImmutable = 2;
			}
		}
	)", PipelineStage::Analysis));

	ContractDefinition const* contract = retrieveContractByName(compiler().ast(""), "C");
	BOOST_REQUIRE(contract);

	SemanticDebugDataTable table = buildSemanticDebugDataTable(*contract);
	SemanticDebugData::ConstPtr data = table.find(contract->id());
	BOOST_REQUIRE(data);
	BOOST_REQUIRE(data->lexicalScopeID);
	BOOST_CHECK_EQUAL(*data->lexicalScopeID, contract->id());
	BOOST_REQUIRE_EQUAL(data->variableDefinitions.size(), 3);

	SemanticDebugVariable const* packedA = findVariableByName(*data, "packedA");
	BOOST_REQUIRE(packedA);
	checkStoragePointer(*packedA, *contract, "0x00", std::nullopt, "0x10");

	SemanticDebugVariable const* packedB = findVariableByName(*data, "packedB");
	BOOST_REQUIRE(packedB);
	checkStoragePointer(*packedB, *contract, "0x00", "0x10", "0x01");

	SemanticDebugVariable const* wide = findVariableByName(*data, "wide");
	BOOST_REQUIRE(wide);
	checkStoragePointer(*wide, *contract, "0x01", std::nullopt, std::nullopt);

	BOOST_CHECK(!findVariableByName(*data, "ignoredConstant"));
	BOOST_CHECK(!findVariableByName(*data, "ignoredImmutable"));
}

BOOST_AUTO_TEST_CASE(inherited_function_variables_have_semantic_metadata)
{
	BOOST_REQUIRE(runFramework(R"(
		contract Base {
			modifier baseGuarded(uint256 guard) {
				_;
			}

			function inherited(uint256 value) public pure returns (uint256 result) {
				return value;
			}
		}

		contract Derived is Base {}
	)", PipelineStage::Analysis));

	ContractDefinition const* base = retrieveContractByName(compiler().ast(""), "Base");
	BOOST_REQUIRE(base);
	ContractDefinition const* derived = retrieveContractByName(compiler().ast(""), "Derived");
	BOOST_REQUIRE(derived);
	FunctionDefinition const* function = findFunction(*base, "inherited");
	BOOST_REQUIRE(function);
	ModifierDefinition const* modifier = findModifier(*base, "baseGuarded");
	BOOST_REQUIRE(modifier);

	// The derived contract's IR contains the inherited definitions with the base
	// contract's AST IDs, so the derived contract's table must cover them.
	SemanticDebugDataTable table = buildSemanticDebugDataTable(*derived);
	SemanticDebugData::ConstPtr data = table.find(function->id());
	BOOST_REQUIRE(data);
	checkFunctionVariableDebugData(
		*data,
		*function,
		*function->parameters().front(),
		*function->returnParameters().front()
	);
	BOOST_CHECK(table.find(modifier->id()));
}

BOOST_AUTO_TEST_CASE(free_functions_have_semantic_metadata)
{
	BOOST_REQUIRE(runFramework(R"(
		function freeHelper(uint256 value) pure returns (uint256 result) {
			return value + 1;
		}

		contract C {
			function f(uint256 value) public pure returns (uint256 result) {
				return freeHelper(value);
			}
		}
	)", PipelineStage::Analysis));

	ContractDefinition const* contract = retrieveContractByName(compiler().ast(""), "C");
	BOOST_REQUIRE(contract);

	FunctionDefinition const* freeFunction = nullptr;
	for (ASTPointer<ASTNode> const& node: compiler().ast("").nodes())
		if (auto const* candidate = dynamic_cast<FunctionDefinition const*>(node.get()))
			freeFunction = candidate;
	BOOST_REQUIRE(freeFunction);

	SemanticDebugDataTable table = buildSemanticDebugDataTable(*contract);
	SemanticDebugData::ConstPtr data = table.find(freeFunction->id());
	BOOST_REQUIRE(data);
	checkFunctionVariableDebugData(
		*data,
		*freeFunction,
		*freeFunction->parameters().front(),
		*freeFunction->returnParameters().front()
	);
}

BOOST_FIXTURE_TEST_CASE(ethdebug_debug_info_implies_ast_id, EthdebugOnlySemanticDebugDataFixture)
{
	BOOST_REQUIRE(runFramework(R"(
		contract C {
			function f(uint256 value) public pure returns (uint256 result) {
				return value;
			}
		}
	)", PipelineStage::Compilation));

	// The AST ID comments are the join key for semantic metadata across the Yul text
	// boundary. Selecting only ethdebug debug info must still produce them.
	std::optional<std::string> const& yulIR = compiler().yulIR("C");
	BOOST_REQUIRE(yulIR);
	BOOST_CHECK(yulIR->find("@ast-id") != std::string::npos);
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
	checkFunctionVariableDebugData(*reparsedData, *function, parameter, returnVariable, false);
}

BOOST_AUTO_TEST_SUITE_END()
