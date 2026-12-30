#pragma once
#include <type_traits>
#include <utility>

constexpr int kMaxBatchViews = 8;

template <int FIRST, int LAST = kMaxBatchViews, typename F>
inline void dispatchBatch(const int b, F&& f)
{
	if constexpr (FIRST <= LAST)
	{
		if (b == FIRST)
		{
			f(std::integral_constant<int, FIRST>{});
			return;
		}
		dispatchBatch<FIRST + 1, LAST>(b, std::forward<F>(f));
	}
}
