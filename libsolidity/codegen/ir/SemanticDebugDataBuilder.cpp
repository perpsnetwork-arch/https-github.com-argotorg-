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

#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace solidity;
using namespace solidity::frontend;
using namespace solidity::langutil;

namespace
{

std::optional<SemanticDebugVariableLocation> stackLocation(VariableDeclaration const& _variable)
{
	if (!_variable.annotation().type)
		return std::nullopt;

	return SemanticDebugVariableLocation{
		.kind = SemanticDebugVariableLocation::Kind::Stack,
		.pointerID = IRVariable(_variable).commaSeparatedList()
	};
}

std::optional<std::string> typeID(VariableDeclaration const& _variable)
{
	if (!_variable.annotation().type)
		return std::nullopt;

	return _variable.annotation().type->identifier();
}

SemanticDebugVariable semanticVariable(VariableDeclaration const& _variable)
{
	return {
		.name = _variable.name(),
		.declarationAstID = _variable.id(),
		.declarationLocation = _variable.location(),
		.typeID = typeID(_variable),
		.location = stackLocation(_variable)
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
