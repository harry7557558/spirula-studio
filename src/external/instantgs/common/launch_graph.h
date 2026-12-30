#pragma once
#include <cuda_runtime.h>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace launch_graph {

constexpr int kMaxArgs = 40;
constexpr unsigned int kMaxArgBytes = 1280;
constexpr int kMaxRecords = 24;
// A deps value is a mask of earlier records, or the all-ones value that means the record just before.
constexpr unsigned int kAfterPrevious = 0xFFFFFFFFu;
constexpr unsigned int recordBit(int i) { return 1u << i; }
static_assert(kMaxRecords < 32, "dependency masks are 32-bit and reserve the all-ones value");
static_assert(CUDART_VERSION >= 12000, "launch_graph updates a graph node's kernel in place: CUDA 12 or newer");

struct Record
{
	const void* func;
	dim3 grid, block;
	unsigned int smem;
	unsigned short nargs;
	unsigned short nbytes;
	unsigned short offs[kMaxArgs];
	unsigned int deps;
	unsigned int background;
	alignas(16) unsigned char bytes[kMaxArgBytes];

	bool sameTopology(const Record& o) const { return deps == o.deps && background == o.background; }
	bool sameLaunch(const Record& o) const
	{
		return func == o.func && smem == o.smem && nargs == o.nargs && nbytes == o.nbytes && block.x == o.block.x
			&& block.y == o.block.y && block.z == o.block.z && grid.x == o.grid.x && grid.y == o.grid.y
			&& grid.z == o.grid.z && std::memcmp(bytes, o.bytes, nbytes) == 0;
	}
	void fillArgs(void** args) const
	{
		for (int i = 0; i < nargs; ++i)
			args[i] = const_cast<unsigned char*>(bytes) + offs[i];
	}
	void copyFrom(const Record& o)
	{
		func = o.func; grid = o.grid; block = o.block; smem = o.smem;
		nargs = o.nargs; nbytes = o.nbytes; deps = o.deps; background = o.background;
		std::memcpy(offs, o.offs, sizeof(unsigned short) * (size_t)o.nargs);
		std::memcpy(bytes, o.bytes, o.nbytes);
	}
};

template <typename T>
constexpr unsigned int alignUp(unsigned int x)
{
	return (x + (unsigned int)alignof(T) - 1u) / (unsigned int)alignof(T) * (unsigned int)alignof(T);
}

template <typename... P>
constexpr unsigned int argBytes()
{
	unsigned int end = 0;
	((end = alignUp<std::decay_t<P>>(end) + (unsigned int)sizeof(std::decay_t<P>)), ...);
	return end;
}

template <typename... P, typename... A>
void describe(Record& r, void (*kernel)(P...), dim3 grid, dim3 block, unsigned int smem, A&&... a)
{
	static_assert(sizeof...(P) == sizeof...(A), "one argument per kernel parameter");
	static_assert(sizeof...(P) <= (size_t)kMaxArgs, "too many kernel parameters for a launch record");
	static_assert(argBytes<P...>() <= kMaxArgBytes, "kernel arguments exceed the launch record buffer");
	r.func = reinterpret_cast<const void*>(kernel);
	r.grid = grid;
	r.block = block;
	r.smem = smem;
	r.deps = kAfterPrevious;
	r.background = 0u;
	r.nargs = (unsigned short)sizeof...(P);
	unsigned int end = 0;
	int i = 0;
	((end = alignUp<std::decay_t<P>>(end), r.offs[i++] = (unsigned short)end,
		end += (unsigned int)sizeof(std::decay_t<P>)), ...);
	r.nbytes = (unsigned short)end;
	std::memset(r.bytes, 0, end);
	i = 0;
	((::new (static_cast<void*>(r.bytes + r.offs[i++])) std::decay_t<P>(std::forward<A>(a))), ...);
}


class List
{
public:
	template <typename K, typename... A>
	void add(K kernel, dim3 grid, dim3 block, unsigned int smem, A&&... a)
	{
		describe(recs[count], kernel, grid, block, smem, std::forward<A>(a)...);
		++count;
	}
	bool empty() const { return count == 0; }
	void append(const Record& r)
	{
		recs[count].copyFrom(r);
		recs[count++].deps = kAfterPrevious;
	}
	void setDependencies(int i, unsigned int mask)
	{
		recs[i].deps = mask;
	}
	void markBackground(int i)
	{
		recs[i].background = 1u;
	}
	void copyFrom(const List& other)
	{
		for (int k = 0; k < other.count; ++k)
			recs[k].copyFrom(other.recs[k]);
		count = other.count;
	}
	cudaError_t launchDirect(cudaStream_t stream)
	{
		void* args[kMaxArgs];
		cudaError_t e = cudaSuccess;
		for (int k = 0; e == cudaSuccess && k < count; ++k)
		{
			const Record& r = recs[k];
			r.fillArgs(args);
			e = cudaLaunchKernel(r.func, r.grid, r.block, args, r.smem, stream);
		}
		count = 0;
		return e;
	}
	int count = 0;
	Record recs[kMaxRecords];
};

struct Recorder
{
	List& list;
	template <typename K, typename... A>
	void operator()(K kernel, dim3 grid, dim3 block, unsigned int smem, A&&... a) const
	{
		list.add(kernel, grid, block, smem, std::forward<A>(a)...);
	}
};

class Graph
{
public:
	static constexpr int kSlots = 6;

	~Graph() { clear(); }

	void clear() noexcept
	{
		for (auto& slot : slots_)
			release(slot);
	}

	cudaError_t launch(List& list, cudaStream_t stream)
	{
		if (list.count == 0)
			return cudaSuccess;
		Slot* s = find(list);
		cudaError_t e = cudaSuccess;
		if (s == nullptr)
		{
			s = victim();
			e = build(*s, list);
			if (e != cudaSuccess)
				release(*s);
		}
		else
		{
			void* args[kMaxArgs];
			for (int i = 0; e == cudaSuccess && i < list.count; ++i)
			{
				const Record& r = list.recs[i];
				Record& in_exec = s->exec_records->recs[i];
				if (r.sameLaunch(in_exec))
					continue;
				r.fillArgs(args);
				cudaKernelNodeParams p = params(r, args);
				e = cudaGraphExecKernelNodeSetParams(s->exec, s->nodes[i], &p);
				if (e == cudaSuccess)
					in_exec.copyFrom(r);
			}
		}
		if (e == cudaSuccess)
			e = cudaGraphLaunch(s->exec, stream);
		list.count = 0;
		if (e != cudaSuccess)
			return e;
		s->last = ++clock_;
		hint_ = (int)(s - slots_);
		return cudaSuccess;
	}

private:
	struct Slot
	{
		std::unique_ptr<List> exec_records;
		cudaGraphNode_t nodes[kMaxRecords] = {};
		cudaGraph_t graph = nullptr;
		cudaGraphExec_t exec = nullptr;
		unsigned long long last = 0;
	};
	Slot slots_[kSlots];
	int hint_ = 0;
	unsigned long long clock_ = 0;

	static cudaKernelNodeParams params(const Record& r, void** args)
	{
		cudaKernelNodeParams p = {};
		p.func = const_cast<void*>(r.func);
		p.gridDim = r.grid;
		p.blockDim = r.block;
		p.sharedMemBytes = r.smem;
		p.kernelParams = args;
		return p;
	}
	static bool matches(const Slot& s, const List& list)
	{
		if (s.exec == nullptr || s.exec_records->count != list.count)
			return false;
		for (int i = 0; i < list.count; ++i)
			if (!list.recs[i].sameTopology(s.exec_records->recs[i]))
				return false;
		return true;
	}
	Slot* find(const List& list)
	{
		if (matches(slots_[hint_], list))
			return &slots_[hint_];
		for (Slot& s : slots_)
			if (&s != &slots_[hint_] && matches(s, list))
				return &s;
		return nullptr;
	}
	Slot* victim()
	{
		Slot* v = &slots_[0];
		for (Slot& s : slots_)
		{
			if (s.exec == nullptr)
				return &s;
			if (s.last < v->last)
				v = &s;
		}
		return v;
	}
	static void release(Slot& s)
	{
		if (s.exec != nullptr)
			cudaGraphExecDestroy(s.exec);
		if (s.graph != nullptr)
			cudaGraphDestroy(s.graph);
		s.exec = nullptr;
		s.graph = nullptr;
	}
	static cudaError_t build(Slot& s, const List& list)
	{
		release(s);
		if (!s.exec_records)
			s.exec_records = std::make_unique<List>();
		cudaError_t e = cudaGraphCreate(&s.graph, 0);
		if (e != cudaSuccess)
			return e;
		void* args[kMaxArgs];
		for (int i = 0; i < list.count; ++i)
		{
			const Record& r = list.recs[i];
			r.fillArgs(args);
			cudaKernelNodeParams p = params(r, args);
			cudaGraphNode_t dep[kMaxRecords];
			size_t ndep = 0;
			if (r.deps == kAfterPrevious)
			{
				if (i > 0)
					dep[ndep++] = s.nodes[i - 1];
			}
			else
			{
				for (int j = 0; j < i; ++j)
					if ((r.deps >> j) & 1u)
						dep[ndep++] = s.nodes[j];
			}
			e = cudaGraphAddKernelNode(&s.nodes[i], s.graph, ndep > 0 ? dep : nullptr, ndep, &p);
			if (e != cudaSuccess)
				return e;
			s.exec_records->recs[i].copyFrom(r);
		}
		s.exec_records->count = list.count;
		bool background = false;
		for (int i = 0; i < list.count; ++i)
			background = background || list.recs[i].background != 0u;
		if (!background)
			return cudaGraphInstantiate(&s.exec, s.graph, 0);
		int least = 0, greatest = 0;
		e = cudaDeviceGetStreamPriorityRange(&least, &greatest);
		if (e != cudaSuccess)
			return e;
		cudaKernelNodeAttrValue ahead = {};
		ahead.priority = greatest;
		for (int i = 0; e == cudaSuccess && i < list.count; ++i)
			if (list.recs[i].background == 0u)
				e = cudaGraphKernelNodeSetAttribute(s.nodes[i], cudaKernelNodeAttributePriority, &ahead);
		if (e != cudaSuccess)
			return e;
		return cudaGraphInstantiate(&s.exec, s.graph, cudaGraphInstantiateFlagUseNodePriority);
	}
};

}
