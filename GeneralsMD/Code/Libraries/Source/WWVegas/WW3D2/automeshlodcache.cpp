// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automeshlod.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <system_error>

namespace AutoMeshLOD {
struct Request {
	std::atomic<bool> ready{false};
	std::shared_ptr<const Chain> levels;
};

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
constexpr uint32_t version = 1;
constexpr size_t maxPending = 48*1024*1024;
const bool profile = std::getenv("ZH_MODEL_LOD_PROFILE") != nullptr;

uint64_t hashBytes(const void *data, size_t size, uint64_t seed=14695981039346656037ull)
{
	const auto *bytes=static_cast<const unsigned char *>(data);
	for (size_t i=0; i<size; ++i) seed=(seed^bytes[i])*1099511628211ull;
	return seed;
}

uint64_t fingerprint(const Source &s)
{
	static_assert(sizeof(Vertex)==52 && sizeof(Triangle)==12, "LOD inputs must not have padding");
	uint64_t h=hashBytes(s.vertices.data(),s.vertices.size()*sizeof(Vertex));
	return hashBytes(s.triangles.data(),s.triangles.size()*sizeof(Triangle),h);
}

// The cache holds only source indices and collapse maps. No material pointers,
// GPU objects or live mesh data. Always check sizes before allocating.
struct Header {
	uint64_t key;
	uint32_t format, count;
};
template<class T>
bool readArray(std::ifstream &f, std::vector<T> &a, size_t limit, uint64_t &digest)
{
	uint32_t n;
	if (!f.read(reinterpret_cast<char *>(&n),sizeof(n)) || !n || n>limit) return false;
	a.resize(n);
	if (!f.read(reinterpret_cast<char *>(a.data()),n*sizeof(T))) return false;
	digest=hashBytes(a.data(),n*sizeof(T),digest);
	return true;
}

bool readCache(const fs::path &file, uint64_t key, const Source &s, Chain &levels)
{
	std::ifstream f(file,std::ios::binary);
	Header h;
	if (!f.read(reinterpret_cast<char *>(&h),sizeof(h)) || h.key!=key ||
		h.format!=version || h.count>MaxLevels) return false;
	uint64_t digest=hashBytes(&h,sizeof(h)),stored;
	Chain data(h.count);
	for (auto &l : data) {
		if (!f.read(reinterpret_cast<char *>(&l.error),sizeof(l.error))) return false;
		digest=hashBytes(&l.error,sizeof(l.error),digest);
		if (!readArray(f,l.vertices,s.vertices.size(),digest) ||
			!readArray(f,l.triangles,s.triangles.size(),digest) ||
			!readArray(f,l.target,s.vertices.size(),digest)) return false;
	}
	if (!f.read(reinterpret_cast<char *>(&stored),sizeof(stored)) || stored!=digest ||
		f.peek()!=std::ifstream::traits_type::eof() || !validate(s,data)) return false;
	levels=std::move(data);
	return true;
}

void writeCache(const fs::path &file, uint64_t key, const Chain &levels)
{
	std::error_code ec;
	fs::create_directories(file.parent_path(),ec);
	if (ec) return;
	auto temp=file;
	temp+="."+std::to_string(Clock::now().time_since_epoch().count())+".tmp";
	std::ofstream f(temp,std::ios::binary|std::ios::trunc);
	if (!f) return;
	const Header h{key,version,uint32_t(levels.size())};
	f.write(reinterpret_cast<const char *>(&h),sizeof(h));
	uint64_t digest=hashBytes(&h,sizeof(h));
	auto array=[&](auto &v){
		const uint32_t count=uint32_t(v.size());
		f.write(reinterpret_cast<const char *>(&count),sizeof(count));
		f.write(reinterpret_cast<const char *>(v.data()),count*sizeof(v[0]));
		digest=hashBytes(v.data(),count*sizeof(v[0]),digest);
	};
	for (auto &l : levels) {
		f.write(reinterpret_cast<const char *>(&l.error),sizeof(l.error));
		digest=hashBytes(&l.error,sizeof(l.error),digest);
		array(l.vertices); array(l.triangles); array(l.target);
	}
	f.write(reinterpret_cast<const char *>(&digest),sizeof(digest));
	f.close();
	if (f) fs::rename(temp,file,ec);
	if (!f || ec) fs::remove(temp,ec);
}

struct Job {
	Source source;
	Ticket ticket;
	std::string name;
	size_t bytes() const { return source.vertices.size()*sizeof(Vertex)+source.triangles.size()*sizeof(Triangle); }
};

struct Worker {
	fs::path path;
	std::mutex mutex;
	std::condition_variable wake;
	std::deque<Job> jobs;
	// Texture/team variants often share all geometry. Keep one immutable
	// collapse chain while any model uses it. Only the worker touches this map.
	std::unordered_map<uint64_t,std::weak_ptr<const Chain>> live;
	std::thread thread;
	size_t bytes=0;
	bool stop=false;
	bool active=true;
	bool busy=false;
	explicit Worker(fs::path folder):path(std::move(folder)) {}
	~Worker()
	{
		{
			std::lock_guard<std::mutex> lock(mutex);
			stop=true;
		}
		wake.notify_all();
		if (thread.joinable()) thread.join();
	}
	void process(Job &job)
	{
		const auto start=Clock::now();
		const uint64_t key=fingerprint(job.source);
		char name[48];
		std::snprintf(name,sizeof(name),"%u-%016llx.lod",version,(unsigned long long)key);
		auto file=path/name;
		auto &entry=live[key];
		auto shared=entry.lock();
		const char *status="shared";
		if (!shared || !validate(job.source,*shared)) {
			auto data=std::make_shared<Chain>();
			const bool hit=!path.empty() && readCache(file,key,job.source,*data);
			if (!hit) {
				*data=simplify(job.source);
				if (!path.empty()) writeCache(file,key,*data);
			}
			status=hit?"cached":"built";
			shared=std::move(data);
			entry=shared;
		}
		job.ticket->levels=shared;
		if (profile) {
			const auto &levels=*shared;
			const auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
			std::fprintf(stderr,"[model-lod] %s %s %.2f ms %zu vertices -> %zu (%zu levels)\n",
				status,job.name.c_str(),ms,job.source.vertices.size(),
				levels.empty()?job.source.vertices.size():levels.back().vertices.size(),levels.size());
		}
	}
	void run()
	{
		for (;;) {
			std::unique_lock<std::mutex> lock(mutex);
			wake.wait(lock,[&]{return stop || (active && !jobs.empty());});
			if (stop) return;
			bytes-=jobs.front().bytes();
			Job job=std::move(jobs.front());
			jobs.pop_front();
			lock.unlock();
			if (job.ticket.use_count()==1) continue; // scene or model unloaded
			const auto start=Clock::now();
			try {
				process(job);
			} catch (...) {
				// A failed optimization must never prevent the original from drawing.
				job.ticket->levels.reset();
			}
			job.ticket->ready.store(true,std::memory_order_release);
			lock.lock();
			// One independent worker. Yield an equal time slice to the renderer
			// during matches. The menu and paused game can use the whole core.
			if (busy) wake.wait_for(lock,Clock::now()-start,[&]{return stop || !busy;});
		}
	}
};

// The display thread owns the worker. Only immutable input and the result
// ticket cross threads. Publication never blocks a draw on a future.
std::unique_ptr<Worker> worker;
}

void configure(const char *directory, int detail, bool busy)
{
	if (!worker) {
		if (detail==FullGeometry) return;
		std::string folder=directory?directory:"";
#ifndef _WIN32
		std::replace(folder.begin(),folder.end(),'\\','/');
		fs::path path(folder);
#else
		fs::path path=fs::u8path(folder);
#endif
		if (!path.empty()) path/="ModelLODCache";
		worker=std::make_unique<Worker>(std::move(path));
	}
	bool active=detail!=FullGeometry;
	if (active==worker->active && worker->busy==busy) return;
	{
		std::lock_guard<std::mutex> guard(worker->mutex);
		worker->active=active;
		worker->busy=busy;
	}
	worker->wake.notify_one();
}
bool enabled() { return worker && worker->active; }
void shutdown() { worker.reset(); }

// Do this before allocating or copying the model on the render thread. Leave
// space for a newly visible mesh even during a bulk preload of a large mod.
bool canSubmit(size_t vertices, size_t triangles, bool visible)
{
	if (!enabled()) return false;
	const size_t limit=visible?maxPending:maxPending*3/4;
	const size_t bytes=vertices*sizeof(Vertex)+triangles*sizeof(Triangle);
	std::lock_guard<std::mutex> lock(worker->mutex);
	return bytes<=limit && worker->bytes<=limit-bytes;
}

Ticket submit(Source &&source, bool animated, const char *name)
{
	if (!enabled()) return {};
	Worker &w=*worker;
	Job job{std::move(source),std::make_shared<Request>(),name?name:""};
	Ticket ticket=job.ticket;
	{
		std::lock_guard<std::mutex> lock(w.mutex);
		if (w.bytes+job.bytes()>maxPending) return {};
		if (!w.thread.joinable()) {
			try { w.thread=std::thread(&Worker::run,&w); }
			catch (const std::system_error &) { return {}; }
		}
		w.bytes+=job.bytes();
		if (animated) w.jobs.push_front(std::move(job));
		else w.jobs.push_back(std::move(job));
	}
	w.wake.notify_one();
	return ticket;
}

const Chain *result(const Ticket &ticket)
{
	static const Chain failed;
	if (!ticket || !ticket->ready.load(std::memory_order_acquire)) return nullptr;
	return ticket->levels?ticket->levels.get():&failed;
}

void prioritize(const Ticket &ticket)
{
	if (!enabled() || !ticket || result(ticket)) return;
	std::lock_guard<std::mutex> lock(worker->mutex);
	auto &q=worker->jobs;
	auto it=std::find_if(q.begin(),q.end(),[&](const Job &j){return j.ticket==ticket;});
	if (it!=q.end()) std::rotate(q.begin(),it,it+1);
}
} // namespace AutoMeshLOD
