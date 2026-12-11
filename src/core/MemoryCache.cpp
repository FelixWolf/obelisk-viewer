#include "viewer/core/DiskCache.hpp"

namespace viewer
{

namespace
{

bool isTexture(CacheKind kind)
{
    return kind == CacheKind::Texture || kind == CacheKind::TextureSource ||
           kind == CacheKind::TextureMask;
}

} // namespace

std::optional<std::vector<uint8_t>> MemoryCache::read(const CacheKey& key)
{
    std::lock_guard lock(mutex_);
    const auto it = entries_.find({key.kind, key.id, key.part});
    if(it == entries_.end())
    {
        return std::nullopt;
    }
    order_.splice(order_.begin(), order_, it->second.used);
    return it->second.bytes;
}

bool MemoryCache::write(const CacheKey& key, std::span<const uint8_t> bytes)
{
    std::lock_guard lock(mutex_);
    const Key k{key.kind, key.id, key.part};
    if(const auto it = entries_.find(k); it != entries_.end())
    {
        erase(it);
    }
    if(limit_ != 0 && bytes.size() > limit_)
    {
        return false;
    }
    order_.push_front(k);
    entries_.emplace(k, Stored{{bytes.begin(), bytes.end()}, order_.begin()});
    size_ += bytes.size();
    trim();
    return true;
}

bool MemoryCache::contains(const CacheKey& key)
{
    std::lock_guard lock(mutex_);
    return entries_.contains({key.kind, key.id, key.part});
}

void MemoryCache::remove(const CacheKey& key)
{
    std::lock_guard lock(mutex_);
    if(const auto it = entries_.find({key.kind, key.id, key.part}); it != entries_.end())
    {
        erase(it);
    }
}

void MemoryCache::clear(CacheKind kind)
{
    std::lock_guard lock(mutex_);
    for(auto it = entries_.begin(); it != entries_.end();)
    {
        const CacheKind k = std::get<0>(it->first);
        if(k == kind || (isTexture(kind) && isTexture(k)))
        {
            erase(it++);
        }
        else
        {
            ++it;
        }
    }
}

void MemoryCache::setLimit(uint64_t bytes)
{
    std::lock_guard lock(mutex_);
    limit_ = bytes;
    trim();
}

uint64_t MemoryCache::size() const
{
    std::lock_guard lock(mutex_);
    return size_;
}

void MemoryCache::erase(std::map<Key, Stored>::iterator it)
{
    size_ -= it->second.bytes.size();
    order_.erase(it->second.used);
    entries_.erase(it);
}

void MemoryCache::trim()
{
    while(limit_ != 0 && size_ > limit_ && !order_.empty())
    {
        erase(entries_.find(order_.back()));
    }
}

} // namespace viewer
