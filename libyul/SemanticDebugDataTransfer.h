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
/**
 * Transfers semantic debug metadata between an AST-ID-keyed side table and Yul ASTs.
 */

#pragma once

#include <liblangutil/SemanticDebugDataTable.h>

namespace solidity::yul
{

class Object;

/// Collects semantic debug metadata attached to the Yul AST nodes of @a _object and
/// all its sub-objects into @a _table, keyed by Solidity AST ID.
/// Existing entries in @a _table are overwritten when the AST carries newer metadata
/// for the same AST ID; entries without a corresponding Yul node are left untouched.
void collectSemanticDebugData(Object const& _object, langutil::SemanticDebugDataTable& _table);

/// Attaches semantic debug metadata from @a _table to all Yul AST nodes of @a _object
/// and its sub-objects whose AST ID has an entry in the table.
/// Stack locations are validated separately against each object's code: a variable
/// whose referenced Yul stack slots no longer exist in that object is attached as
/// OptimizedOut there, even if the slots still exist in a sibling object.
void applySemanticDebugData(Object& _object, langutil::SemanticDebugDataTable const& _table);

}
