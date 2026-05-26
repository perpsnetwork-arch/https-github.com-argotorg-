.. index:: ethdebug, debug info, metadata

**************************
ETHDebug Internal Metadata
**************************

.. warning::

   ETHDebug support is experimental. The internal representation described here is
   intended for compiler development and may change before the public ETHDebug
   output is stabilized.

The compiler can emit debug information in the
`ethdebug format <https://github.com/ethdebug/format>`_. The JSON outputs are
validated against the upstream schemas, but the compiler does not construct that
JSON directly during the Solidity-to-Yul lowering. This internal representation
is the compiler-side carrier for semantic information that needs to survive the
Yul pipeline before it can be lowered into public ETHDebug type and pointer
entities.

This page describes the internal representation used for semantic debug metadata.
It complements :doc:`source_mappings`, which describe source ranges and bytecode
instruction mapping.

Overview
========

The internal ETHDebug metadata flow is:

1. Solidity analysis assigns stable AST IDs and type information to declarations.
2. The IR generator prints AST ID comments into generated Yul when AST ID debug
   info is enabled.
3. The compiler builds a side table keyed by Solidity AST ID.
4. Generated Yul is parsed and analyzed into a ``YulStack``.
5. Semantic metadata is attached to Yul ``DebugData`` objects by matching the
   AST ID in each Yul node's debug data.
6. If the Yul optimizer reparses optimized IR, semantic metadata is collected
   before reparse and reattached afterward by AST ID.

The AST ID is the join key. It allows semantic information from the Solidity AST
to survive the text-based Yul print/parse boundary.

Core Structures
===============

``langutil::DebugData`` is the common debug payload carried by Yul AST nodes.
For ETHDebug, it contains:

* the native Yul source location,
* the original Solidity source location,
* the optional Solidity AST ID,
* optional semantic debug metadata.

The semantic payload is represented by ``langutil::SemanticDebugData``. It
currently contains:

* ``lexicalScopeID``: the Solidity AST ID of the lexical scope represented by
  this metadata,
* ``variableDefinitions``: the variables introduced in that scope.

Each ``SemanticDebugVariable`` contains:

* ``name``: Solidity source-level name,
* ``declarationAstID``: AST ID of the Solidity declaration,
* ``declarationLocation``: Solidity source location of the declaration,
* ``typeID``: compiler-internal Solidity type identifier,
* ``location``: initial internal variable location.

The variable location is represented by ``SemanticDebugVariableLocation``. The
location kind can describe stack, storage, transient storage, memory, calldata,
immutable, constant, or optimized-out values. The current first implementation
populates stack locations for function parameters and named return variables.

Side Table
==========

``langutil::SemanticDebugDataTable`` maps Solidity AST IDs to
``SemanticDebugData`` instances.

This table is intentionally separate from the Yul AST because generated IR is
still passed through textual Yul at multiple points. The table lets the compiler
reattach semantic metadata whenever a Yul AST is reconstructed from text.

The table is used in two places:

* ``CompilerStack`` builds the table from the Solidity contract and attaches it
  after generated IR is parsed into a ``YulStack``.
* ``YulStack::reparse()`` collects semantic metadata before printing and parsing
  optimized IR, then reattaches it to the new Yul AST by AST ID.

Current Producer
================

The current Solidity-side producer is
``frontend::buildSemanticDebugDataTable(ContractDefinition const&)``.

It records named function parameters, named modifier parameters, and named
function return variables.
For each variable it stores:

* the declaration name,
* the declaration AST ID,
* the declaration source location,
* the compiler type identifier, for example ``t_uint256``,
* the initial Yul stack slot name used by IR generation.

The stack pointer is based on ``IRVariable`` and therefore matches the names used
by generated IR, such as ``var_value_42`` for a Solidity variable named
``value`` with AST ID ``42``. Multi-slot variables use the comma-separated stack
slot list produced by ``IRVariable``.

Current Scope
=============

This is not yet the complete ETHDebug variable model. The current scope is a
minimal internal carrier and first real producer:

* function parameters,
* modifier parameters,
* named function return variables,
* initial stack locations.

Local variables, state variables, storage pointers, memory pointers, calldata
pointers, optimizer location updates, and the final mapping to public ETHDebug
type and pointer schema objects are still future work.

Type and Pointer Mapping
========================

The current ``typeID`` is the compiler's existing internal type identifier. This
is useful as a stable compiler-side key, but it is not the final ETHDebug type
schema representation.

Similarly, the current stack ``pointerID`` is an internal pointer into generated
Yul stack slots. It is sufficient to connect Solidity declarations with their
initial IR variables, but it still needs to be lowered into the public ETHDebug
pointer model.

Future work should define:

* Solidity type to ETHDebug type mapping,
* Solidity/Yul variable location to ETHDebug pointer mapping,
* optimizer rules for updating, splitting, merging, or removing variable
  locations,
* schema-validated emission of the resulting type and pointer entities.

Testing
========

The internal metadata plumbing is covered by focused tests:

* ``DebugDataTest`` checks that ``DebugData`` can carry semantic metadata and
  that the AST-ID side table resolves it.
* ``YulDebugDataTest`` checks that semantic metadata survives Yul reparse by AST
  ID.
* ``SemanticDebugDataTest`` checks that Solidity function variables produce
  semantic metadata with declaration IDs, type IDs, and initial stack locations.

These tests deliberately target the internal model. Schema validation tests cover
the public ETHDebug JSON output separately.
