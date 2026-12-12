"""Exercise the actual read-only native-image observer without Vulkan or gameplay."""
from pathlib import Path
import re,subprocess,sys,tempfile
source=Path(sys.argv[1]).read_text()
function=re.search(r'const GpuImage\* inspect_cached_image\(uint64_t guest\) \{.*?\n\}',source,re.S)
assert function
prefix=r'''
#include <atomic>
#include <cassert>
#include <cstdint>
#include <map>
#include <memory>
#include <tuple>
namespace nx::nvn {
struct GpuImage {int resident=0;};
struct Texture {bool descriptor_copy=false;uint64_t memory=0;uint32_t format=0,width=0,height=0,depth=0,levels=0,target=0,samples=0;std::atomic<uint32_t> pool_swizzle{0};std::shared_ptr<GpuImage> image;};
struct StorageKey {uint64_t memory=0;uint32_t format=0,width=0,height=0,depth=0,levels=0,target=0,samples=0,swizzle=0;
bool operator<(const StorageKey& b)const{return std::tie(memory,format,width,height,depth,levels,target,samples,swizzle)<std::tie(b.memory,b.format,b.width,b.height,b.depth,b.levels,b.target,b.samples,b.swizzle);}};
struct HeldImage {std::shared_ptr<GpuImage> image;uint64_t used;};
std::map<StorageKey,HeldImage> held;
Texture* current=nullptr;
template<class T>T* get(uint64_t guest){return guest?current:nullptr;}
auto& descriptor_images(){return held;}
'''
suffix=r'''
}
int main(){using namespace nx::nvn;
assert(!inspect_cached_image(0));assert(!inspect_cached_image(1));
Texture texture;current=&texture;texture.image=std::make_shared<GpuImage>();auto* own=texture.image.get();
assert(inspect_cached_image(1)==own&&held.empty());
texture.descriptor_copy=true;texture.memory=42;texture.format=1;texture.width=1280;texture.height=720;texture.pool_swizzle=19;
StorageKey key{42,1,1280,720,0,0,0,0,19};held.emplace(key,HeldImage{std::move(texture.image),123});
const auto owners=held.begin()->second.image.use_count();
assert(!texture.image);assert(inspect_cached_image(1)==own);assert(held.size()==1&&held.begin()->second.used==123);
assert(held.begin()->second.image.use_count()==owners); // no additional retained owner
assert(own->resident==0); // metadata observation cannot restore paged-out contents
texture.pool_swizzle=20;assert(!inspect_cached_image(1));assert(held.size()==1&&held.begin()->second.used==123);
texture.pool_swizzle=19;assert(inspect_cached_image(1)==own);
texture.width=640;assert(!inspect_cached_image(1)); // no unrelated storage/incarnation
}
'''
with tempfile.TemporaryDirectory(prefix='sp2-temporal-inspection-') as temp:
    folder=Path(temp);cpp=folder/'fixture.cpp';cpp.write_text(prefix+function.group()+suffix)
    executable=folder/'fixture'
    subprocess.run(['g++','-std=c++20','-O1','-g','-fsanitize=address,undefined',str(cpp),'-o',str(executable)],check=True)
    subprocess.run([str(executable)],check=True)
print('PASS actual cached-image observer: moved descriptors, R8 swizzle, missing storage, no mutation/ownership/restore')
