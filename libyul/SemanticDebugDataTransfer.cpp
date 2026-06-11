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

#include <libyul/SemanticDebugDataTransfer.h>

#include <libyul/AST.h>
#include <libyul/Object.h>
#include <libyul/optimiser/NameCollector.h>

#include <liblangutil/SemanticDebugData.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using namespace solidity;
using namespace solidity::yul;
using namespace solidity::langutil;

namespace
{

/// Applies a rewriting function to every debug data pointer in a Yul AST,
/// including the ones on names in declarations, parameter and return variable lists.
class DebugDataRewriter
{
public:
	using Rewriter = std::function<langutil::DebugData::ConstPtr(langutil::DebugData::ConstPtr const&)>;

	explicit DebugDataRewriter(Rewriter _rewriter): m_rewriter(std::move(_rewriter)) {}

	void operator()(Block& _block) { visitNode(_block); }

private:
	template<typename T>
	void visitNode(std::vector<T>& _nodes)
	{
		for (T& node: _nodes)
			visitNode(node);
	}

	template<typename T>
	void visitNode(std::unique_ptr<T>& _node)
	{
		if (_node)
			visitNode(*_node);
	}

	template<typename... T>
	void visitNode(std::variant<T...>& _node)
	{
		std::visit([this](auto& node) { this->visitNode(node); }, _node);
	}

	template<typename NodeType>
	void visitNode(NodeType& _node)
	{
		_node.debugData = m_rewriter(_node.debugData);

		if constexpr (std::is_same_v<NodeType, Block>)
			visitNode(_node.statements);
		else if constexpr (std::is_same_v<NodeType, FunctionDefinition>)
		{
			visitNode(_node.parameters);
			visitNode(_node.returnVariables);
			visitNode(_node.body);
		}
		else if constexpr (std::is_same_v<NodeType, VariableDeclaration>)
		{
			visitNode(_node.variables);
			visitNode(_node.value);
		}
		else if constexpr (std::is_same_v<NodeType, Assignment>)
		{
			visitNode(_node.variableNames);
			visitNode(_node.value);
		}
		else if constexpr (std::is_same_v<NodeType, FunctionCall>)
		{
			visitNode(_node.functionName);
			visitNode(_node.arguments);
		}
		else if constexpr (std::is_same_v<NodeType, ExpressionStatement>)
			visitNode(_node.expression);
		else if constexpr (std::is_same_v<NodeType, If>)
		{
			visitNode(_node.condition);
			visitNode(_node.body);
		}
		else if constexpr (std::is_same_v<NodeType, Switch>)
		{
			visitNode(_node.expression);
			visitNode(_node.cases);
		}
		else if constexpr (std::is_same_v<NodeType, Case>)
		{
			visitNode(_node.value);
			visitNode(_node.body);
		}
		else if constexpr (std::is_same_v<NodeType, ForLoop>)
		{
			visitNode(_node.pre);
			visitNode(_node.condition);
			visitNode(_node.post);
			visitNode(_node.body);
		}
		// NameWithDebugData, Identifier, Literal, BuiltinName, Break, Continue and
		// Leave carry nothing but debug data.
	}

	Rewriter m_rewriter;
};

/// The Yul AST is exposed as const to discourage structural modification. Rewriting
/// debug data in place changes neither the AST structure nor any names, so analysis
/// info keyed by node addresses remains valid. Replacing the AST with a modified
/// copy instead would invalidate AsmAnalysisInfo. This is the single sanctioned
/// mutation point; do not const_cast the AST anywhere else.
Block& mutableCodeRoot(Object& _object)
{
	return const_cast<Block&>(_object.code()->root());
}

void collectSemanticDebugDataFromRoot(Block& _root, SemanticDebugDataTable& _table)
{
	DebugDataRewriter collector{[&](langutil::DebugData::ConstPtr const& _debugData) {
		if (_debugData && _debugData->astID && _debugData->semanticDebugData)
			_table.set(*_debugData->astID, _debugData->semanticDebugData);
		return _debugData;
	}};
	collector(_root);
}

std::set<std::string> declaredVariableNames(Block const& _root)
{
	std::set<std::string> names;
	for (auto const& name: NameCollector(_root, NameCollector::OnlyVariables).names())
		names.insert(name.str());
	return names;
}

bool stackPointerSurvives(SemanticDebugPointer const& _pointer, std::set<std::string> const& _yulNames)
{
	if (_pointer.pointerClass == SemanticDebugPointer::Class::Region)
	{
		if (!_pointer.location || *_pointer.location != SemanticDebugPointer::Location::Stack || !_pointer.slot)
			return true;
		return _yulNames.count(*_pointer.slot) != 0;
	}

	if (_pointer.pointerClass == SemanticDebugPointer::Class::Group)
		return std::all_of(
			_pointer.group.begin(),
			_pointer.group.end(),
			[&](SemanticDebugPointer const& _part) { return stackPointerSurvives(_part, _yulNames); }
		);

	return true;
}

bool stackLocationSurvives(SemanticDebugVariable const& _variable, std::set<std::string> const& _yulNames)
{
	if (
		!_variable.location ||
		_variable.location->kind != SemanticDebugVariableLocation::Kind::Stack ||
		!_variable.ethdebugPointer
	)
		return true;

	return stackPointerSurvives(*_variable.ethdebugPointer, _yulNames);
}

SemanticDebugVariable optimizedOutVariable(SemanticDebugVariable _variable)
{
	_variable.location = SemanticDebugVariableLocation{
		.kind = SemanticDebugVariableLocation::Kind::OptimizedOut,
		.pointerID = std::nullopt
	};
	_variable.ethdebugPointer = std::nullopt;
	return _variable;
}

SemanticDebugData::ConstPtr updateSemanticDebugDataLocations(
	SemanticDebugData::ConstPtr const& _debugData,
	std::set<std::string> const& _yulNames
)
{
	if (!_debugData)
		return nullptr;

	SemanticDebugData result = *_debugData;
	bool changed = false;
	for (SemanticDebugVariable& variable: result.variableDefinitions)
		if (!stackLocationSurvives(variable, _yulNames))
		{
			variable = optimizedOutVariable(std::move(variable));
			changed = true;
		}

	if (!changed)
		return _debugData;

	return std::make_shared<SemanticDebugData const>(std::move(result));
}

SemanticDebugDataTable updateSemanticDebugDataLocations(
	SemanticDebugDataTable const& _table,
	std::set<std::string> const& _yulNames
)
{
	SemanticDebugDataTable result;
	for (auto const& [astID, debugData]: _table.entries())
		result.set(astID, updateSemanticDebugDataLocations(debugData, _yulNames));
	return result;
}

void applySemanticDebugDataToCode(Object& _object, SemanticDebugDataTable const& _table)
{
	SemanticDebugDataTable updated = updateSemanticDebugDataLocations(
		_table,
		declaredVariableNames(_object.code()->root())
	);
	DebugDataRewriter rewriter{[&](langutil::DebugData::ConstPtr const& _debugData) -> langutil::DebugData::ConstPtr {
		if (!_debugData)
			return _debugData;

		SemanticDebugData::ConstPtr semanticDebugData = updated.find(_debugData->astID);
		if (!semanticDebugData)
			return _debugData;

		return langutil::DebugData::create(
			_debugData->nativeLocation,
			_debugData->originLocation,
			_debugData->astID,
			std::move(semanticDebugData)
		);
	}};
	rewriter(mutableCodeRoot(_object));
}

}

void yul::collectSemanticDebugData(Object const& _object, SemanticDebugDataTable& _table)
{
	if (_object.hasCode())
		// Collection only reads debug data; the rewriter returns each pointer unchanged.
		collectSemanticDebugDataFromRoot(mutableCodeRoot(const_cast<Object&>(_object)), _table);

	for (auto const& subNode: _object.subObjects)
		if (auto const* subObject = dynamic_cast<Object const*>(subNode.get()))
			collectSemanticDebugData(*subObject, _table);
}

void yul::applySemanticDebugData(Object& _object, SemanticDebugDataTable const& _table)
{
	if (_object.hasCode())
		applySemanticDebugDataToCode(_object, _table);

	for (auto const& subNode: _object.subObjects)
		if (auto* subObject = dynamic_cast<Object*>(subNode.get()))
			applySemanticDebugData(*subObject, _table);
}
