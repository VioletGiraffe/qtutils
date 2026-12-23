#pragma once
#include "assert/advanced_assert.h"
#include "container/set_operations.hpp"
#include "lang/type_traits_fast.hpp"

#include <algorithm>
#include <deque>
#include <vector>

template <typename T>
class CHistoryList
{
public:
	using container_type = std::deque<T>;
	explicit CHistoryList(size_t maxSize = 2000) noexcept :
		_currentIndex{ size_t_max },
		_maxSize{ maxSize }
	{}

	// Access and status
	[[nodiscard]] inline bool empty() const { return _list.empty(); }
	[[nodiscard]] inline size_t size() const { return _list.size(); }
	[[nodiscard]] inline size_t maxSize() const { return _maxSize; }
	inline void clear() { _list.clear(); }

	[[nodiscard]] inline typename container_type::const_iterator begin() const { return _list.begin(); }
	[[nodiscard]] inline typename container_type::const_iterator end() const { return _list.end(); }
	[[nodiscard]] inline typename container_type::const_reverse_iterator rbegin() const { return _list.rbegin(); }
	[[nodiscard]] inline typename container_type::const_reverse_iterator rend() const { return _list.rend(); }

	[[nodiscard]] inline const T& front() const { return _list.front(); }
	[[nodiscard]] inline const T& back() const { return _list.back(); }

	[[nodiscard]] inline const T& operator[](size_t index) const { return _list[index]; }

	[[nodiscard]] inline bool historyLocationSet() const { return _currentIndex < _list.size(); }

	[[nodiscard]] inline const container_type& list() const { return _list; }

	[[nodiscard]] size_t currentIndex() const;
	[[nodiscard]] const T& currentItem() const;

	[[nodiscard]] bool isAtEnd() const;
	[[nodiscard]] bool isAtBeginning() const;

	// Actions
	void addLatest(const T& item);
	// Replaces the whole history. The last of several equal items is kept, and the newest item becomes current
	void assign(const std::vector<T>& items);
	const T& navigateBack();
	const T& navigateForward();
	void setCurrentIndex(size_t index);

private:
	container_type _list;
	size_t         _currentIndex;
	const size_t   _maxSize;
};

template <typename T>
const T& CHistoryList<T>::navigateForward()
{
	if (_currentIndex < size() - 1)
		_currentIndex = currentIndex() + 1;
	return currentItem();
}

template <typename T>
const T& CHistoryList<T>::navigateBack()
{
	if (_currentIndex > 0)
		_currentIndex = currentIndex() - 1;
	return currentItem();
}

template <typename T>
void CHistoryList<T>::setCurrentIndex(const size_t index)
{
	assert_and_return_r(index < size(), );
	_currentIndex = index;
}

template <typename T>
const T& CHistoryList<T>::currentItem() const
{
	if (!empty())
		return _list[currentIndex()];
	else
	{
		static const T blank{};
		return blank;
	}
}

template <typename T>
bool CHistoryList<T>::isAtEnd() const
{
	assert_r(empty() || _currentIndex < size());
	return !empty() && _currentIndex == size() - 1;
}

template <typename T>
bool CHistoryList<T>::isAtBeginning() const
{
	assert_r(empty() || _currentIndex < size());
	return !empty() && _currentIndex == 0;
}

template <typename T>
size_t CHistoryList<T>::currentIndex() const
{
	if (empty())
		return size_t_max;
	else if (_currentIndex < size())
		return _currentIndex;
	else
		return size() - 1;
}

template <typename T>
void CHistoryList<T>::addLatest(const T& item)
{
	if (!empty() && currentItem() == item) // currentItem() of an empty list is a default value
		return;

	// Never read item after the list changes: it may refer to an element of _list
	const auto currentPosition = std::find(_list.begin(), _list.end(), item);
	if (currentPosition == _list.end())
		_list.push_back(item);
	else
	{
		// The items after the moved one shift by one: the cursor must stay on its item
		if (static_cast<size_t>(currentPosition - _list.begin()) < _currentIndex)
			--_currentIndex;
		std::rotate(currentPosition, currentPosition + 1, _list.end());
	}

	// The items ahead of the cursor go to the front: going back from the new item must lead to the item that was current
	if (size() > 1)
		std::rotate(_list.begin(), _list.begin() + _currentIndex + 1, _list.end() - 1);

	if (_list.size() > _maxSize)
		_list.pop_front();

	_currentIndex = _list.size() - 1;
}

template <typename T>
void CHistoryList<T>::assign(const std::vector<T>& items)
{
	_list = container_type(items.begin(), items.end());
	_list = SetOperations::uniqueElements<SetOperations::ItemOrder::KeepLastOccurrence>(_list);
	// Trim to size - erase old (first) items
	if (const auto size = _list.size(); size > _maxSize)
		_list.erase(_list.begin(), _list.begin() + size - _maxSize);

	_currentIndex = _list.size() - 1;
}
