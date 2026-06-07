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

#pragma once

#include <liblangutil/SemanticDebugData.h>

#include <cstdint>
#include <map>
#include <optional>
#include <utility>

namespace solidity::langutil
{

class SemanticDebugDataTable
{
public:
	void set(int64_t _astID, SemanticDebugData::ConstPtr _debugData)
	{
		m_byASTID[_astID] = std::move(_debugData);
	}

	SemanticDebugData::ConstPtr find(std::optional<int64_t> _astID) const
	{
		if (!_astID)
			return nullptr;

		auto const it = m_byASTID.find(*_astID);
		return it == m_byASTID.end() ? nullptr : it->second;
	}

	bool empty() const
	{
		return m_byASTID.empty();
	}

	std::map<int64_t, SemanticDebugData::ConstPtr> const& entries() const
	{
		return m_byASTID;
	}

private:
	std::map<int64_t, SemanticDebugData::ConstPtr> m_byASTID;
};

} // namespace solidity::langutil
