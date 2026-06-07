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

#include <libyul/YulStack.h>

#include <libyul/AST.h>
#include <libyul/AsmAnalysis.h>
#include <libyul/AsmAnalysisInfo.h>
#include <libyul/backends/evm/ssa/SSACFGBuilder.h>
#include <libyul/backends/evm/ssa/io/JSONExporter.h>
#include <libyul/backends/evm/ssa/transform/OptimizationPipeline.h>
#include <libyul/backends/evm/EthAssemblyAdapter.h>
#include <libyul/backends/evm/EVMCodeTransform.h>
#include <libyul/backends/evm/EVMDialect.h>
#include <libyul/backends/evm/EVMObjectCompiler.h>
#include <libyul/ObjectParser.h>
#include <libyul/optimiser/Semantics.h>
#include <libyul/optimiser/ASTWalker.h>
#include <libyul/optimiser/Suite.h>
#include <libevmasm/Assembly.h>
#include <libevmasm/Ethdebug.h>
#include <liblangutil/Scanner.h>
#include <liblangutil/SemanticDebugDataTable.h>
#include <liblangutil/SourceReferenceFormatter.h>

#include <boost/algorithm/string.hpp>

#include <algorithm>
#include <optional>
#include <set>

using namespace solidity;
using namespace solidity::frontend;
using namespace solidity::yul;
using namespace solidity::langutil;
using namespace solidity::util;

namespace
{

class YulNameCollector: public ASTWalker
{
public:
	using ASTWalker::operator();

	void operator()(Identifier const& _identifier) override
	{
		names.insert(_identifier.name.str());
	}

	void operator()(VariableDeclaration const& _varDecl) override
	{
		insertNames(_varDecl.variables);
		ASTWalker::operator()(_varDecl);
	}

	void operator()(FunctionDefinition const& _function) override
	{
		insertNames(_function.parameters);
		insertNames(_function.returnVariables);
		ASTWalker::operator()(_function);
	}

	std::set<std::string> names;

private:
	void insertNames(NameWithDebugDataList const& _names)
	{
		for (NameWithDebugData const& name: _names)
			names.insert(name.name.str());
	}
};

void collectYulNames(YulNameCollector& _collector, Object const& _object)
{
	if (_object.hasCode())
		_collector(_object.code()->root());

	for (auto const& subNode: _object.subObjects)
		if (auto const* subObject = dynamic_cast<Object const*>(subNode.get()))
			collectYulNames(_collector, *subObject);
}

std::set<std::string> collectYulNames(Object const& _object)
{
	YulNameCollector collector;
	collectYulNames(collector, _object);
	return std::move(collector.names);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, langutil::DebugData::ConstPtr const& _debugData)
{
	if (_debugData && _debugData->astID && _debugData->semanticDebugData)
		_table.set(*_debugData->astID, _debugData->semanticDebugData);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, NameWithDebugData const& _name)
{
	collectSemanticDebugData(_table, _name.debugData);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Literal const& _literal);
void collectSemanticDebugData(SemanticDebugDataTable& _table, Identifier const& _identifier);
void collectSemanticDebugData(SemanticDebugDataTable& _table, BuiltinName const& _builtin);
void collectSemanticDebugData(SemanticDebugDataTable& _table, FunctionName const& _functionName);
void collectSemanticDebugData(SemanticDebugDataTable& _table, Expression const& _expression);
void collectSemanticDebugData(SemanticDebugDataTable& _table, Case const& _case);
void collectSemanticDebugData(SemanticDebugDataTable& _table, Statement const& _statement);
void collectSemanticDebugData(SemanticDebugDataTable& _table, Block const& _block);

template <typename T>
void collectSemanticDebugData(SemanticDebugDataTable& _table, std::vector<T> const& _nodes)
{
	for (auto const& node: _nodes)
		collectSemanticDebugData(_table, node);
}

template <typename T>
void collectSemanticDebugData(SemanticDebugDataTable& _table, std::unique_ptr<T> const& _node)
{
	if (_node)
		collectSemanticDebugData(_table, *_node);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Literal const& _literal)
{
	collectSemanticDebugData(_table, _literal.debugData);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Identifier const& _identifier)
{
	collectSemanticDebugData(_table, _identifier.debugData);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, BuiltinName const& _builtin)
{
	collectSemanticDebugData(_table, _builtin.debugData);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, FunctionName const& _functionName)
{
	std::visit([&](auto const& node) { collectSemanticDebugData(_table, node); }, _functionName);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, FunctionCall const& _call)
{
	collectSemanticDebugData(_table, _call.debugData);
	collectSemanticDebugData(_table, _call.functionName);
	collectSemanticDebugData(_table, _call.arguments);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Expression const& _expression)
{
	std::visit([&](auto const& node) { collectSemanticDebugData(_table, node); }, _expression);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, ExpressionStatement const& _statement)
{
	collectSemanticDebugData(_table, _statement.debugData);
	collectSemanticDebugData(_table, _statement.expression);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Assignment const& _assignment)
{
	collectSemanticDebugData(_table, _assignment.debugData);
	collectSemanticDebugData(_table, _assignment.variableNames);
	collectSemanticDebugData(_table, _assignment.value);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, VariableDeclaration const& _varDecl)
{
	collectSemanticDebugData(_table, _varDecl.debugData);
	collectSemanticDebugData(_table, _varDecl.variables);
	collectSemanticDebugData(_table, _varDecl.value);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, FunctionDefinition const& _function)
{
	collectSemanticDebugData(_table, _function.debugData);
	collectSemanticDebugData(_table, _function.parameters);
	collectSemanticDebugData(_table, _function.returnVariables);
	collectSemanticDebugData(_table, _function.body);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, If const& _if)
{
	collectSemanticDebugData(_table, _if.debugData);
	collectSemanticDebugData(_table, _if.condition);
	collectSemanticDebugData(_table, _if.body);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Case const& _case)
{
	collectSemanticDebugData(_table, _case.debugData);
	collectSemanticDebugData(_table, _case.value);
	collectSemanticDebugData(_table, _case.body);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Switch const& _switch)
{
	collectSemanticDebugData(_table, _switch.debugData);
	collectSemanticDebugData(_table, _switch.expression);
	collectSemanticDebugData(_table, _switch.cases);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, ForLoop const& _forLoop)
{
	collectSemanticDebugData(_table, _forLoop.debugData);
	collectSemanticDebugData(_table, _forLoop.pre);
	collectSemanticDebugData(_table, _forLoop.condition);
	collectSemanticDebugData(_table, _forLoop.post);
	collectSemanticDebugData(_table, _forLoop.body);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Break const& _break)
{
	collectSemanticDebugData(_table, _break.debugData);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Continue const& _continue)
{
	collectSemanticDebugData(_table, _continue.debugData);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Leave const& _leave)
{
	collectSemanticDebugData(_table, _leave.debugData);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Statement const& _statement)
{
	std::visit([&](auto const& node) { collectSemanticDebugData(_table, node); }, _statement);
}

void collectSemanticDebugData(SemanticDebugDataTable& _table, Block const& _block)
{
	collectSemanticDebugData(_table, _block.debugData);
	collectSemanticDebugData(_table, _block.statements);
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

void collectSemanticDebugData(SemanticDebugDataTable& _table, Object const& _object)
{
	if (_object.hasCode())
		collectSemanticDebugData(_table, _object.code()->root());

	for (auto const& subNode: _object.subObjects)
		if (auto const* subObject = dynamic_cast<Object const*>(subNode.get()))
			collectSemanticDebugData(_table, *subObject);
}

langutil::DebugData::ConstPtr reattachSemanticDebugData(
	langutil::DebugData::ConstPtr const& _debugData,
	SemanticDebugDataTable const& _table
)
{
	if (!_debugData)
		return nullptr;

	auto semanticDebugData = _table.find(_debugData->astID);
	if (!semanticDebugData)
		return _debugData;

	return langutil::DebugData::create(
		_debugData->nativeLocation,
		_debugData->originLocation,
		_debugData->astID,
		std::move(semanticDebugData)
	);
}

void reattachSemanticDebugData(langutil::DebugData::ConstPtr& _debugData, SemanticDebugDataTable const& _table)
{
	_debugData = reattachSemanticDebugData(static_cast<langutil::DebugData::ConstPtr const&>(_debugData), _table);
}

void reattachSemanticDebugData(NameWithDebugData& _name, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_name.debugData, _table);
}

void reattachSemanticDebugData(Literal& _literal, SemanticDebugDataTable const& _table);
void reattachSemanticDebugData(Identifier& _identifier, SemanticDebugDataTable const& _table);
void reattachSemanticDebugData(BuiltinName& _builtin, SemanticDebugDataTable const& _table);
void reattachSemanticDebugData(FunctionName& _functionName, SemanticDebugDataTable const& _table);
void reattachSemanticDebugData(Expression& _expression, SemanticDebugDataTable const& _table);
void reattachSemanticDebugData(Case& _case, SemanticDebugDataTable const& _table);
void reattachSemanticDebugData(Statement& _statement, SemanticDebugDataTable const& _table);
void reattachSemanticDebugData(Block& _block, SemanticDebugDataTable const& _table);

template <typename T>
void reattachSemanticDebugData(std::vector<T>& _nodes, SemanticDebugDataTable const& _table)
{
	for (auto& node: _nodes)
		reattachSemanticDebugData(node, _table);
}

template <typename T>
void reattachSemanticDebugData(std::unique_ptr<T>& _node, SemanticDebugDataTable const& _table)
{
	if (_node)
		reattachSemanticDebugData(*_node, _table);
}

void reattachSemanticDebugData(Literal& _literal, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_literal.debugData, _table);
}

void reattachSemanticDebugData(Identifier& _identifier, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_identifier.debugData, _table);
}

void reattachSemanticDebugData(BuiltinName& _builtin, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_builtin.debugData, _table);
}

void reattachSemanticDebugData(FunctionName& _functionName, SemanticDebugDataTable const& _table)
{
	std::visit([&](auto& node) { reattachSemanticDebugData(node, _table); }, _functionName);
}

void reattachSemanticDebugData(FunctionCall& _call, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_call.debugData, _table);
	reattachSemanticDebugData(_call.functionName, _table);
	reattachSemanticDebugData(_call.arguments, _table);
}

void reattachSemanticDebugData(Expression& _expression, SemanticDebugDataTable const& _table)
{
	std::visit([&](auto& node) { reattachSemanticDebugData(node, _table); }, _expression);
}

void reattachSemanticDebugData(ExpressionStatement& _statement, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_statement.debugData, _table);
	reattachSemanticDebugData(_statement.expression, _table);
}

void reattachSemanticDebugData(Assignment& _assignment, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_assignment.debugData, _table);
	reattachSemanticDebugData(_assignment.variableNames, _table);
	reattachSemanticDebugData(_assignment.value, _table);
}

void reattachSemanticDebugData(VariableDeclaration& _varDecl, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_varDecl.debugData, _table);
	reattachSemanticDebugData(_varDecl.variables, _table);
	reattachSemanticDebugData(_varDecl.value, _table);
}

void reattachSemanticDebugData(FunctionDefinition& _function, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_function.debugData, _table);
	reattachSemanticDebugData(_function.parameters, _table);
	reattachSemanticDebugData(_function.returnVariables, _table);
	reattachSemanticDebugData(_function.body, _table);
}

void reattachSemanticDebugData(If& _if, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_if.debugData, _table);
	reattachSemanticDebugData(_if.condition, _table);
	reattachSemanticDebugData(_if.body, _table);
}

void reattachSemanticDebugData(Case& _case, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_case.debugData, _table);
	reattachSemanticDebugData(_case.value, _table);
	reattachSemanticDebugData(_case.body, _table);
}

void reattachSemanticDebugData(Switch& _switch, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_switch.debugData, _table);
	reattachSemanticDebugData(_switch.expression, _table);
	reattachSemanticDebugData(_switch.cases, _table);
}

void reattachSemanticDebugData(ForLoop& _forLoop, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_forLoop.debugData, _table);
	reattachSemanticDebugData(_forLoop.pre, _table);
	reattachSemanticDebugData(_forLoop.condition, _table);
	reattachSemanticDebugData(_forLoop.post, _table);
	reattachSemanticDebugData(_forLoop.body, _table);
}

void reattachSemanticDebugData(Break& _break, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_break.debugData, _table);
}

void reattachSemanticDebugData(Continue& _continue, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_continue.debugData, _table);
}

void reattachSemanticDebugData(Leave& _leave, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_leave.debugData, _table);
}

void reattachSemanticDebugData(Statement& _statement, SemanticDebugDataTable const& _table)
{
	std::visit([&](auto& node) { reattachSemanticDebugData(node, _table); }, _statement);
}

void reattachSemanticDebugData(Block& _block, SemanticDebugDataTable const& _table)
{
	reattachSemanticDebugData(_block.debugData, _table);
	reattachSemanticDebugData(_block.statements, _table);
}

void reattachSemanticDebugData(Object& _object, SemanticDebugDataTable const& _table)
{
	if (_object.hasCode())
		reattachSemanticDebugData(const_cast<Block&>(_object.code()->root()), _table);

	for (auto& subNode: _object.subObjects)
		if (auto* subObject = dynamic_cast<Object*>(subNode.get()))
			reattachSemanticDebugData(*subObject, _table);
}

}

CharStream const& YulStack::charStream(std::string const& _sourceName) const
{
	yulAssert(m_charStream, "");
	yulAssert(m_charStream->name() == _sourceName, "");
	return *m_charStream;
}

bool YulStack::parse(std::string const& _sourceName, std::string const& _source)
{
	yulAssert(m_stackState == Empty);
	try
	{
		m_charStream = std::make_unique<CharStream>(_source, _sourceName);
		std::shared_ptr<Scanner> scanner = std::make_shared<Scanner>(*m_charStream);
		m_parserResult = ObjectParser(m_errorReporter, EVMDialect::strictAssemblyForEVMObjects(m_evmVersion)).parse(scanner, false);
	}
	catch (UnimplementedFeatureError const& _error)
	{
		reportUnimplementedFeatureError(_error);
		return false;
	}

	if (!m_errorReporter.hasErrors())
		m_stackState = Parsed;

	return m_stackState == Parsed;
}

bool YulStack::parseAndAnalyze(std::string const& _sourceName, std::string const& _source)
{
	m_errors.clear();
	yulAssert(m_stackState == Empty);

	if (!parse(_sourceName, _source))
		return false;

	yulAssert(m_stackState == Parsed);
	yulAssert(m_parserResult, "");
	yulAssert(m_parserResult->hasCode());

	return analyzeParsed();
}

void YulStack::optimize()
{
	yulAssert(m_stackState >= AnalysisSuccessful, "Analysis was not successful.");
	yulAssert(m_parserResult);

	try
	{
		if (
			!m_optimiserSettings.runYulOptimiser &&
			yul::MSizeFinder::containsMSize(*m_parserResult)
		)
			return;

		auto [optimizeStackAllocation, yulOptimiserSteps, yulOptimiserCleanupSteps] = [&]() -> std::tuple<bool, std::string, std::string>
		{
			if (!m_optimiserSettings.runYulOptimiser)
			{
				// Yul optimizer disabled, but empty sequence (:) explicitly provided
				if (OptimiserSuite::isEmptyOptimizerSequence(m_optimiserSettings.yulOptimiserSteps + ":" + m_optimiserSettings.yulOptimiserCleanupSteps))
					return std::make_tuple(true, "", "");
				// Yul optimizer disabled, and no sequence explicitly provided (assumes default sequence)
				else
				{
					yulAssert(
						m_optimiserSettings.yulOptimiserSteps == OptimiserSettings::DefaultYulOptimiserSteps &&
						m_optimiserSettings.yulOptimiserCleanupSteps == OptimiserSettings::DefaultYulOptimiserCleanupSteps
					);
					// Defaults are the minimum necessary to avoid running into "Stack too deep" constantly.
					return std::make_tuple(true, "u", "");
				}
			}
			return std::make_tuple(
				m_optimiserSettings.optimizeStackAllocation,
				m_optimiserSettings.yulOptimiserSteps,
				m_optimiserSettings.yulOptimiserCleanupSteps
			);
		}();

		m_stackState = Parsed;
		solAssert(m_objectOptimizer);
		m_objectOptimizer->optimize(
			*m_parserResult,
			ObjectOptimizer::Settings{
				m_evmVersion,
				optimizeStackAllocation,
				yulOptimiserSteps,
				yulOptimiserCleanupSteps,
				m_optimiserSettings.expectedExecutionsPerDeployment
			}
		);

		// Optimizer does not maintain correct native source locations in the AST.
		// We can work around it by regenerating the AST from scratch from optimized IR.
		reparse();
	}
	catch (UnimplementedFeatureError const& _error)
	{
		reportUnimplementedFeatureError(_error);
	}
}

bool YulStack::analyzeParsed()
{
	yulAssert(m_stackState >= Parsed);
	yulAssert(m_parserResult, "");
	return analyzeParsed(*m_parserResult);
}

bool YulStack::analyzeParsed(Object& _object)
{
	yulAssert(m_stackState >= Parsed);
	yulAssert(_object.hasCode());
	_object.analysisInfo = std::make_shared<AsmAnalysisInfo>();

	AsmAnalyzer analyzer(
		*_object.analysisInfo,
		m_errorReporter,
		EVMDialect::strictAssemblyForEVMObjects(m_evmVersion),
		{},
		_object.summarizeStructure()
	);

	bool success = false;
	try
	{
		success = analyzer.analyze(_object.code()->root());
		for (auto& subNode: _object.subObjects)
			if (auto subObject = dynamic_cast<Object*>(subNode.get()))
				if (!analyzeParsed(*subObject))
					success = false;
	}
	catch (UnimplementedFeatureError const& _error)
	{
		reportUnimplementedFeatureError(_error);
		success = false;
	}

	if (success)
		m_stackState = AnalysisSuccessful;

	return success;
}

void YulStack::compileEVM(AbstractAssembly& _assembly, bool _optimize, bool _viaSSACFG) const
{
	EVMObjectCompiler::compile(*m_parserResult, _assembly, _optimize, _viaSSACFG);
}

void YulStack::reparse()
{
	yulAssert(m_parserResult);
	yulAssert(m_charStream);

	// NOTE: it is important for the source printed here to exactly match what the compiler will
	// eventually output to the user. In particular, debug info must be exactly the same.
	// Otherwise source locations will be off.
	SemanticDebugDataTable semanticDebugData;
	collectSemanticDebugData(semanticDebugData, *m_parserResult);
	std::string source = print();

	YulStack cleanStack(
		m_evmVersion,
		m_optimiserSettings,
		m_debugInfoSelection,
		m_soliditySourceProvider,
		m_objectOptimizer
	);
	bool reanalysisSuccessful = cleanStack.parseAndAnalyze(m_charStream->name(), source);
	yulAssert(
		reanalysisSuccessful,
		source + "\n\n"
		"Invalid IR generated:\n" +
		SourceReferenceFormatter::formatErrorInformation(cleanStack.errors(), cleanStack) + "\n"
	);

	m_stackState = AnalysisSuccessful;
	m_parserResult = std::move(cleanStack.m_parserResult);
	if (!semanticDebugData.empty())
	{
		SemanticDebugDataTable updatedSemanticDebugData = updateSemanticDebugDataLocations(
			semanticDebugData,
			collectYulNames(*m_parserResult)
		);
		reattachSemanticDebugData(*m_parserResult, updatedSemanticDebugData);
	}

	// NOTE: We keep the char stream, and errors, even though they no longer match the object,
	// because it's the original source that matters to the user. Optimized code may have different
	// locations and fewer warnings.
}

MachineAssemblyObject YulStack::assemble(Machine _machine, bool _viaSSACFG)
{
	yulAssert(m_stackState >= AnalysisSuccessful);
	yulAssert(m_parserResult, "");
	yulAssert(m_parserResult->hasCode(), "");
	yulAssert(m_parserResult->analysisInfo, "");

	switch (_machine)
	{
	case Machine::EVM:
		return assembleWithDeployed({}, _viaSSACFG).first;
	}
	unreachable();
}

std::pair<MachineAssemblyObject, MachineAssemblyObject>
YulStack::assembleWithDeployed(std::optional<std::string_view> _deployName, bool _viaSSACFG)
{
	yulAssert(m_charStream);

	auto [creationAssembly, deployedAssembly] = assembleEVMWithDeployed(_deployName, _viaSSACFG);
	if (!creationAssembly)
	{
		yulAssert(!deployedAssembly);
		return {MachineAssemblyObject{}, MachineAssemblyObject{}};
	}

	MachineAssemblyObject creationObject;
	MachineAssemblyObject deployedObject;
	try
	{
		creationObject.bytecode = std::make_shared<evmasm::LinkerObject>(creationAssembly->assemble());
		yulAssert(creationObject.bytecode->immutableReferences.empty(), "Leftover immutables.");
		creationObject.assembly = creationAssembly;
		creationObject.sourceMappings = std::make_unique<std::string>();
		for (auto const& codeSection: creationAssembly->codeSections())
		{
			*creationObject.sourceMappings += evmasm::AssemblyItem::computeSourceMapping(
				codeSection.items,
				{{m_charStream->name(), 0}}
			);
		}
		if (debugInfoSelection().ethdebug)
			creationObject.ethdebug = evmasm::ethdebug::program(creationObject.assembly->name(), 0, *creationObject.assembly, *creationObject.bytecode);

		if (deployedAssembly)
		{
			deployedObject.bytecode = std::make_shared<evmasm::LinkerObject>(deployedAssembly->assemble());
			deployedObject.assembly = deployedAssembly;
			if (debugInfoSelection().ethdebug)
				deployedObject.ethdebug = evmasm::ethdebug::program(deployedObject.assembly->name(), 0, *deployedObject.assembly, *deployedObject.bytecode);
			solAssert(deployedAssembly->codeSections().size() == 1);
			deployedObject.sourceMappings = std::make_unique<std::string>(
				evmasm::AssemblyItem::computeSourceMapping(
					deployedAssembly->codeSections().front().items,
					{{m_charStream->name(), 0}}
					)
			);
		}
	}
	catch (Error const& _error)
	{
		m_errorReporter.codeGenerationError(_error);
		return {MachineAssemblyObject{}, MachineAssemblyObject{}};
	}
	catch (UnimplementedFeatureError const& _error)
	{
		reportUnimplementedFeatureError(_error);
		return {MachineAssemblyObject{}, MachineAssemblyObject{}};
	}

	return {std::move(creationObject), std::move(deployedObject)};
}

std::pair<std::shared_ptr<evmasm::Assembly>, std::shared_ptr<evmasm::Assembly>>
YulStack::assembleEVMWithDeployed(std::optional<std::string_view> _deployName, bool _viaSSACFG)
{
	yulAssert(m_stackState >= AnalysisSuccessful);
	yulAssert(m_parserResult, "");
	yulAssert(m_parserResult->hasCode(), "");
	yulAssert(m_parserResult->analysisInfo, "");

	evmasm::Assembly assembly(m_evmVersion, true, {});
	EthAssemblyAdapter adapter(assembly);

	// NOTE: We always need stack optimization when Yul optimizer is disabled (unless code contains
	// msize). It being disabled just means that we don't use the full step sequence. We still run
	// it with the minimal steps required to avoid "stack too deep".
	bool optimize = m_optimiserSettings.optimizeStackAllocation || (
		!m_optimiserSettings.runYulOptimiser &&
		!yul::MSizeFinder::containsMSize(*m_parserResult)
	);
	try
	{
		compileEVM(adapter, optimize, _viaSSACFG);

		assembly.optimise(evmasm::Assembly::OptimiserSettings::translateSettings(m_optimiserSettings));

		std::optional<evmasm::SubAssemblyID> subIndex;

		// Pick matching assembly if name was given
		if (_deployName.has_value())
		{
			for (size_t i = 0; i < assembly.numSubs(); i++)
				if (assembly.sub({i}).name() == _deployName)
				{
					subIndex = {i};
					break;
				}

			solAssert(subIndex.has_value(), "Failed to find object to be deployed.");
		}
		// Otherwise use heuristic: If there is a single sub-assembly, this is likely the object to be deployed.
		else if (assembly.numSubs() == 1)
			subIndex = {0};

		if (subIndex.has_value())
		{
			evmasm::Assembly& runtimeAssembly = assembly.sub(*subIndex);
			return {std::make_shared<evmasm::Assembly>(assembly), std::make_shared<evmasm::Assembly>(runtimeAssembly)};
		}
	}
	catch (Error const& _error)
	{
		m_errorReporter.codeGenerationError(_error);
		return {nullptr, nullptr};
	}
	catch (UnimplementedFeatureError const& _error)
	{
		reportUnimplementedFeatureError(_error);
		return {nullptr, nullptr};
	}

	return {std::make_shared<evmasm::Assembly>(assembly), nullptr};
}

std::string YulStack::print() const
{
	yulAssert(m_stackState >= Parsed);
	yulAssert(m_parserResult, "");
	yulAssert(m_parserResult->hasCode(), "");
	return (m_debugInfoSelection.ethdebug ? "/// ethdebug: enabled\n" : "") + m_parserResult->toString(
		m_debugInfoSelection,
		m_soliditySourceProvider
	) + "\n";
}

Json YulStack::astJson() const
{
	yulAssert(m_stackState >= Parsed);
	yulAssert(m_parserResult, "");
	yulAssert(m_parserResult->hasCode(), "");
	return  m_parserResult->toJson();
}

Json YulStack::cfgJson() const
{
	yulAssert(m_parserResult, "");
	yulAssert(m_parserResult->hasCode(), "");
	yulAssert(m_parserResult->analysisInfo, "");
	// FIXME: we should not regenerate the cfg, but for now this is sufficient for testing purposes
	auto exportCFGFromObject = [&](Object const& _object) -> Json {
		// with this set to `true`, assignments of the type `let x := 42` are preserved and added as assignment
		// operations to the control flow graphs
		bool constexpr keepLiteralAssignments = true;
		// NOTE: The block Ids are reset for each object
		std::unique_ptr<ssa::ControlFlowGraphs> controlFlowGraphs = ssa::SSACFGBuilder::build(
			*_object.analysisInfo,
			EVMDialect::strictAssemblyForEVMObjects(m_evmVersion),
			_object.code()->root(),
			keepLiteralAssignments
		);
		ssa::transform::optimize(*controlFlowGraphs);
		std::unique_ptr<ssa::ControlFlowGraphsLiveness> liveness = std::make_unique<ssa::ControlFlowGraphsLiveness>(*controlFlowGraphs);
		return ssa::io::json::exportControlFlow(*controlFlowGraphs, liveness.get());
	};

	std::function<Json(std::vector<std::shared_ptr<ObjectNode>>)> exportCFGFromSubObjects;
	exportCFGFromSubObjects = [&](std::vector<std::shared_ptr<ObjectNode>> _subObjects) -> Json {
		Json subObjectsJson = Json::object();
		for (std::shared_ptr<ObjectNode> const& subObjectNode: _subObjects)
			if (Object const* subObject = dynamic_cast<Object const*>(subObjectNode.get()))
			{
				subObjectsJson[subObject->name] = exportCFGFromObject(*subObject);
				subObjectsJson["type"] = "subObject";
				if (!subObject->subObjects.empty())
					subObjectsJson[subObject->name]["subObjects"] = exportCFGFromSubObjects(subObject->subObjects);
			}
		return subObjectsJson;
	};

	Object const& object = *m_parserResult.get();
	Json jsonObject = Json::object();
	jsonObject[object.name] = exportCFGFromObject(object);
	jsonObject["type"] = "Object";
	if (!object.subObjects.empty())
		jsonObject[object.name]["subObjects"] = exportCFGFromSubObjects(object.subObjects);
	return jsonObject;
}

std::shared_ptr<Object> YulStack::parserResult() const
{
	yulAssert(m_stackState >= AnalysisSuccessful, "Analysis was not successful.");
	yulAssert(m_parserResult, "");
	yulAssert(m_parserResult->hasCode(), "");
	return m_parserResult;
}

void YulStack::attachSemanticDebugData(SemanticDebugDataTable const& _table)
{
	yulAssert(m_stackState >= AnalysisSuccessful, "Analysis was not successful.");
	yulAssert(m_parserResult, "");
	if (!_table.empty())
		reattachSemanticDebugData(*m_parserResult, _table);
}

Dialect const& YulStack::dialect() const
{
	yulAssert(m_stackState >= AnalysisSuccessful);
	yulAssert(m_parserResult && m_parserResult->dialect());
	return *m_parserResult->dialect();
}

void YulStack::reportUnimplementedFeatureError(UnimplementedFeatureError const& _error)
{
	yulAssert(m_charStream);
	yulAssert(_error.comment(), "Errors must include a message for the user.");
	if (_error.sourceLocation().sourceName)
		yulAssert(*_error.sourceLocation().sourceName == m_charStream->name());
	m_errorReporter.unimplementedFeatureError(1920_error, _error.sourceLocation(), *_error.comment());
}
