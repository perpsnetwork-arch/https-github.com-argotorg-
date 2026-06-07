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

#include <memory>
#include <optional>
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

SemanticDebugVariable semanticVariable(VariableDeclaration const& _variable)
{
	return {
		.name = _variable.name(),
		.declarationAstID = _variable.id(),
		.declarationLocation = _variable.location(),
		.typeID = typeID(_variable),
		.ethdebugType = ethdebugType(_variable),
		.location = stackLocation(_variable),
		.ethdebugPointer = stackPointer(_variable)
	};
}

void appendVariables(
	std::vector<SemanticDebugVariable>& _variables,
	std::vector<ASTPointer<VariableDeclaration>> const& _declarations
)
{
	for (ASTPointer<VariableDeclaration> const& declaration: _declarations)
		if (!declaration->name().empty())
			_variables.emplace_back(semanticVariable(*declaration));
}

template <typename Callable>
void addCallable(SemanticDebugDataTable& _table, Callable const& _callable)
{
	std::vector<SemanticDebugVariable> variables;
	appendVariables(variables, _callable.parameters());
	appendVariables(variables, _callable.returnParameters());

	if (variables.empty())
		return;

	_table.set(_callable.id(), std::make_shared<SemanticDebugData const>(SemanticDebugData{
		.lexicalScopeID = _callable.id(),
		.variableDefinitions = std::move(variables)
	}));
}

}

SemanticDebugDataTable solidity::frontend::buildSemanticDebugDataTable(ContractDefinition const& _contract)
{
	SemanticDebugDataTable table;

	for (FunctionDefinition const* function: _contract.definedFunctions())
		addCallable(table, *function);

	for (ModifierDefinition const* modifier: _contract.functionModifiers())
		addCallable(table, *modifier);

	return table;
}
