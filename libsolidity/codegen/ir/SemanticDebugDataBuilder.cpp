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

#include <libsolidity/codegen/ir/SemanticDebugDataBuilder.h>

#include <libsolidity/ast/AST.h>
#include <libsolidity/ast/Types.h>
#include <libsolidity/codegen/ir/IRVariable.h>

#include <liblangutil/SemanticDebugData.h>

#include <libsolutil/Common.h>
#include <libsolutil/Numeric.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace solidity;
using namespace solidity::frontend;
using namespace solidity::langutil;

namespace
{

std::string dataLocationName(DataLocation _location)
{
	switch (_location)
	{
	case DataLocation::Storage:
		return "storage";
	case DataLocation::Transient:
		return "transient";
	case DataLocation::CallData:
		return "calldata";
	case DataLocation::Memory:
		return "memory";
	}
	solAssert(false, "Invalid data location.");
	return "";
}

SemanticDebugType semanticType(Type const& _type)
{
	SemanticDebugType result;

	switch (_type.category())
	{
	case Type::Category::Address:
	{
		auto const& addressType = dynamic_cast<AddressType const&>(_type);
		result.typeClass = SemanticDebugType::Class::Elementary;
		result.kind = SemanticDebugType::Kind::Address;
		result.payable = addressType.stateMutability() == StateMutability::Payable;
		break;
	}
	case Type::Category::Integer:
	{
		auto const& integerType = dynamic_cast<IntegerType const&>(_type);
		result.typeClass = SemanticDebugType::Class::Elementary;
		result.kind = integerType.isSigned() ? SemanticDebugType::Kind::Int : SemanticDebugType::Kind::Uint;
		result.bits = integerType.numBits();
		break;
	}
	case Type::Category::FixedPoint:
	{
		auto const& fixedPointType = dynamic_cast<FixedPointType const&>(_type);
		result.typeClass = SemanticDebugType::Class::Elementary;
		result.kind = fixedPointType.isSigned() ? SemanticDebugType::Kind::Fixed : SemanticDebugType::Kind::Ufixed;
		result.bits = fixedPointType.numBits();
		result.places = fixedPointType.fractionalDigits();
		break;
	}
	case Type::Category::Bool:
		result.typeClass = SemanticDebugType::Class::Elementary;
		result.kind = SemanticDebugType::Kind::Bool;
		break;
	case Type::Category::FixedBytes:
	{
		auto const& bytesType = dynamic_cast<FixedBytesType const&>(_type);
		result.typeClass = SemanticDebugType::Class::Elementary;
		result.kind = SemanticDebugType::Kind::Bytes;
		result.bytes = bytesType.numBytes();
		break;
	}
	case Type::Category::Array:
	{
		auto const& arrayType = dynamic_cast<ArrayType const&>(_type);
		result.typeClass = arrayType.isByteArrayOrString() ?
			SemanticDebugType::Class::Elementary :
			SemanticDebugType::Class::Complex;
		result.kind = arrayType.isString() ?
			SemanticDebugType::Kind::String :
			(arrayType.isByteArray() ? SemanticDebugType::Kind::Bytes : SemanticDebugType::Kind::Array);
		result.dataLocation = dataLocationName(arrayType.location());
		result.dynamic = arrayType.isDynamicallySized();
		break;
	}
	case Type::Category::Contract:
	{
		auto const& contractType = dynamic_cast<ContractType const&>(_type);
		result.typeClass = SemanticDebugType::Class::Elementary;
		result.kind = SemanticDebugType::Kind::Contract;
		result.payable = contractType.isPayable();
		break;
	}
	case Type::Category::Struct:
	{
		auto const& structType = dynamic_cast<StructType const&>(_type);
		result.typeClass = SemanticDebugType::Class::Complex;
		result.kind = SemanticDebugType::Kind::Struct;
		result.dataLocation = dataLocationName(structType.location());
		break;
	}
	case Type::Category::Enum:
		result.typeClass = SemanticDebugType::Class::Elementary;
		result.kind = SemanticDebugType::Kind::Enum;
		break;
	case Type::Category::UserDefinedValueType:
		result.typeClass = SemanticDebugType::Class::Complex;
		result.kind = SemanticDebugType::Kind::Alias;
		break;
	case Type::Category::Tuple:
		result.typeClass = SemanticDebugType::Class::Complex;
		result.kind = SemanticDebugType::Kind::Tuple;
		break;
	case Type::Category::Mapping:
		result.typeClass = SemanticDebugType::Class::Complex;
		result.kind = SemanticDebugType::Kind::Mapping;
		result.dataLocation = "storage";
		break;
	case Type::Category::Function:
		result.typeClass = SemanticDebugType::Class::Unknown;
		result.kind = SemanticDebugType::Kind::Function;
		break;
	case Type::Category::RationalNumber:
	case Type::Category::StringLiteral:
	case Type::Category::ArraySlice:
	case Type::Category::TypeType:
	case Type::Category::Modifier:
	case Type::Category::Magic:
	case Type::Category::Module:
	case Type::Category::InaccessibleDynamic:
		break;
	}

	return result;
}

SemanticDebugPointer stackRegionPointer(std::string _name, std::string _slot)
{
	SemanticDebugPointer result;
	result.pointerClass = SemanticDebugPointer::Class::Region;
	result.location = SemanticDebugPointer::Location::Stack;
	result.name = std::move(_name);
	result.slot = std::move(_slot);
	return result;
}

std::string pointerExpression(u256 const& _value)
{
	return toCompactHexWithPrefix(_value);
}

std::string storagePointerID(ContractDefinition const& _contract, VariableDeclaration const& _variable)
{
	return "storage_" + std::to_string(_contract.id()) + "_" + std::to_string(_variable.id());
}

std::optional<SemanticDebugVariableLocation> stackLocation(VariableDeclaration const& _variable)
{
	if (!_variable.annotation().type)
		return std::nullopt;

	return SemanticDebugVariableLocation{
		.kind = SemanticDebugVariableLocation::Kind::Stack,
		.pointerID = IRVariable(_variable).commaSeparatedList()
	};
}

std::optional<SemanticDebugPointer> stackPointer(VariableDeclaration const& _variable)
{
	if (!_variable.annotation().type)
		return std::nullopt;

	std::vector<std::string> stackSlots = IRVariable(_variable).stackSlots();
	if (stackSlots.empty())
		return std::nullopt;

	if (stackSlots.size() == 1)
		return stackRegionPointer(_variable.name(), stackSlots.front());

	SemanticDebugPointer result;
	result.pointerClass = SemanticDebugPointer::Class::Group;
	result.name = _variable.name();
	for (std::string& stackSlot: stackSlots)
		result.group.emplace_back(stackRegionPointer(stackSlot, stackSlot));
	return result;
}

SemanticDebugVariableLocation storageLocation(ContractDefinition const& _contract, VariableDeclaration const& _variable)
{
	return {
		.kind = SemanticDebugVariableLocation::Kind::Storage,
		.pointerID = storagePointerID(_contract, _variable)
	};
}

SemanticDebugPointer storagePointer(VariableDeclaration const& _variable, u256 const& _slot, unsigned _offset)
{
	solAssert(_variable.annotation().type, "Storage variable type expected.");
	Type const& type = *_variable.annotation().type;
	u256 const byteLength = u256(type.storageBytes()) * type.storageSize();

	SemanticDebugPointer result;
	result.pointerClass = SemanticDebugPointer::Class::Region;
	result.location = SemanticDebugPointer::Location::Storage;
	result.name = _variable.name();
	result.slot = pointerExpression(_slot);
	if (_offset != 0)
		result.offset = pointerExpression(u256(_offset));
	if (_offset != 0 || byteLength != 32)
		result.length = pointerExpression(byteLength);
	return result;
}

std::optional<std::string> typeID(VariableDeclaration const& _variable)
{
	if (!_variable.annotation().type)
		return std::nullopt;

	return _variable.annotation().type->identifier();
}

std::optional<SemanticDebugType> ethdebugType(VariableDeclaration const& _variable)
{
	if (!_variable.annotation().type)
		return std::nullopt;

	return semanticType(*_variable.annotation().type);
}

SemanticDebugVariable baseSemanticVariable(VariableDeclaration const& _variable)
{
	return {
		.name = _variable.name(),
		.declarationAstID = _variable.id(),
		.declarationLocation = _variable.location(),
		.typeID = typeID(_variable),
		.ethdebugType = ethdebugType(_variable),
		.location = std::nullopt,
		.ethdebugPointer = std::nullopt
	};
}

SemanticDebugVariable stackSemanticVariable(VariableDeclaration const& _variable)
{
	SemanticDebugVariable result = baseSemanticVariable(_variable);
	result.location = stackLocation(_variable);
	result.ethdebugPointer = stackPointer(_variable);
	return result;
}

SemanticDebugVariable storageSemanticVariable(
	ContractDefinition const& _contract,
	VariableDeclaration const& _variable,
	u256 const& _slot,
	unsigned _offset
)
{
	SemanticDebugVariable result = baseSemanticVariable(_variable);
	result.location = storageLocation(_contract, _variable);
	result.ethdebugPointer = storagePointer(_variable, _slot, _offset);
	return result;
}

void appendVariables(
	std::vector<SemanticDebugVariable>& _variables,
	std::vector<ASTPointer<VariableDeclaration>> const& _declarations
)
{
	for (ASTPointer<VariableDeclaration> const& declaration: _declarations)
		if (!declaration->name().empty())
			_variables.emplace_back(stackSemanticVariable(*declaration));
}

void appendCallableVariables(std::vector<SemanticDebugVariable>& _variables, FunctionDefinition const& _function)
{
	appendVariables(_variables, _function.parameters());
	appendVariables(_variables, _function.returnParameters());
}

void appendCallableVariables(std::vector<SemanticDebugVariable>& _variables, ModifierDefinition const& _modifier)
{
	appendVariables(_variables, _modifier.parameters());
}

template <typename Callable>
void addCallable(SemanticDebugDataTable& _table, Callable const& _callable)
{
	std::vector<SemanticDebugVariable> variables;
	appendCallableVariables(variables, _callable);

	if (variables.empty())
		return;

	_table.set(_callable.id(), std::make_shared<SemanticDebugData const>(SemanticDebugData{
		.lexicalScopeID = _callable.id(),
		.variableDefinitions = std::move(variables)
	}));
}

void addStorageVariables(SemanticDebugDataTable& _table, ContractDefinition const& _contract)
{
	auto const* typeType = dynamic_cast<TypeType const*>(_contract.type());
	solAssert(typeType, "Contract TypeType expected.");
	auto const* contractType = dynamic_cast<ContractType const*>(typeType->actualType());
	solAssert(contractType, "Contract type expected.");

	std::vector<SemanticDebugVariable> variables;
	for (auto const& [variable, slot, offset]: contractType->linearizedStateVariables(DataLocation::Storage))
		if (!variable->name().empty())
			variables.emplace_back(storageSemanticVariable(_contract, *variable, slot, offset));

	if (variables.empty())
		return;

	_table.set(_contract.id(), std::make_shared<SemanticDebugData const>(SemanticDebugData{
		.lexicalScopeID = _contract.id(),
		.variableDefinitions = std::move(variables)
	}));
}

}

SemanticDebugDataTable solidity::frontend::buildSemanticDebugDataTable(ContractDefinition const& _contract)
{
	SemanticDebugDataTable table;

	addStorageVariables(table, _contract);

	// Inherited functions and modifiers are compiled into the most derived contract's IR
	// with the AST IDs of their original definitions, so all linearized base contracts
	// must contribute entries.
	for (ContractDefinition const* contract: _contract.annotation().linearizedBaseContracts)
	{
		for (FunctionDefinition const* function: contract->definedFunctions())
			addCallable(table, *function);

		for (ModifierDefinition const* modifier: contract->functionModifiers())
			addCallable(table, *modifier);
	}

	// Free functions reachable through imports are compiled into the contract's IR as well.
	SourceUnit const& sourceUnit = _contract.sourceUnit();
	std::set<SourceUnit const*> sourceUnits = sourceUnit.referencedSourceUnits(true);
	sourceUnits.insert(&sourceUnit);
	for (SourceUnit const* unit: sourceUnits)
		for (ASTPointer<ASTNode> const& node: unit->nodes())
			if (auto const* freeFunction = dynamic_cast<FunctionDefinition const*>(node.get()))
				addCallable(table, *freeFunction);

	return table;
}
