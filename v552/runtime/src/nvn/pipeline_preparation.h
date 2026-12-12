#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
namespace nx::nvn {
struct PipelineKey;struct ProgramLayout;
void pipeline_recipe_record(const PipelineKey&,const ProgramLayout&);
void pipeline_recipe_save();
bool pipeline_preparation_device_init();
struct PipelinePreparationProgress {uint32_t total=0,done=0,built=0,skipped=0,failed=0;};
int prepare_known_pipelines(std::atomic<bool>& cancel,const std::function<void(PipelinePreparationProgress)>& progress);
int prepare_known_pipelines_ui();
#ifdef NX_PIPELINE_PREPARATION_FIXTURE
int record_pipeline_fixture();
int resource_profile_fixture();
int resource_reuse_fixture();
int host_aes_wrapper_fixture();
int sync_chunk_fixture();
int buffer_range_fixture();
int compact_uniform_fixture();
int parallel_upload_fixture();
#endif
}
