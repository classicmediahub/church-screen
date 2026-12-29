// Church Screen Listener: offline scripture detection for OBS. Licence: GPL-2.0-or-later
#include <obs-module.h>
#include <media-io/audio-resampler.h>
#include <whisper.h>
#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>
#include "parser.hpp"

OBS_DECLARE_MODULE()

struct Listener {
	std::string model, bible, target;
	std::unordered_map<std::string, std::string> verses;
	std::vector<float> audio;
	std::mutex lock;
	std::thread worker;
	std::atomic<bool> running{false};
	audio_resampler_t *resampler = nullptr;
};

static void show(const std::string &target, const std::string &text)
{
	obs_source_t *source = obs_get_source_by_name(target.c_str());
	if (!source) return;
	obs_data_t *data = obs_data_create();
	obs_data_set_string(data, "text", text.c_str());
	obs_source_update(source, data);
	obs_data_release(data);
	obs_source_release(source);
}

static void work(Listener *l)
{
	whisper_context *ctx = whisper_init_from_file_with_params(l->model.c_str(), whisper_context_default_params());
	if (!ctx) {
		blog(LOG_ERROR, "[church-screen] cannot load model");
		show(l->target, "Church Screen: cannot load the speech model");
		return;
	}
	blog(LOG_INFO, "[church-screen] model loaded, listening");
	show(l->target, "Church Screen is listening");
	std::string last;
	int waited = 0;
	while (l->running) {
		std::this_thread::sleep_for(std::chrono::seconds(1));
		std::vector<float> clip;
		{ std::lock_guard<std::mutex> g(l->lock); clip = l->audio; }
		if (clip.size() < 2 * WHISPER_SAMPLE_RATE) {
			if (last.empty() && ++waited == 10) show(l->target, "Church Screen: no sound from the microphone");
			continue;
		}
		float power = 0;
		for (float s : clip) power += s * s;
		if (power / clip.size() < 0.000001f) continue; // skip silence
		whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
		p.language = "en";
		p.no_context = true;
		p.audio_ctx = 512; // only process about 10 s of audio, not 30 s
		p.single_segment = true;
		p.max_tokens = 48;
		p.temperature_inc = 0.0f; // never retry, retries are slow
		p.print_progress = false;
		p.initial_prompt = "Turn to John 3:16, Romans 8:28, Psalm 23:1.";
		auto began = std::chrono::steady_clock::now();
		if (whisper_full(ctx, p, clip.data(), (int)clip.size()) != 0) continue;
		std::string heard;
		for (int i = 0; i < whisper_full_n_segments(ctx); i++) heard += whisper_full_get_segment_text(ctx, i);
		double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
		blog(LOG_INFO, "[church-screen] %.1f s, heard: %s", took, heard.c_str());
		std::string ref = find_reference(heard);
		// Until the first verse is found, show what was heard so problems are visible
		if (last.empty() && !l->verses.count(ref))
			show(l->target, "Church Screen is listening (" + std::to_string((int)(took + 0.5)) + " s per check)");
		auto verse = l->verses.find(ref);
		if (ref != last && verse != l->verses.end()) {
			show(l->target, verse->second + "\n" + ref + " (KJV)");
			last = ref;
		}
	}
	whisper_free(ctx);
}

static void stop(Listener *l)
{
	l->running = false;
	if (l->worker.joinable()) l->worker.join();
}

static void update(void *d, obs_data_t *s)
{
	Listener *l = (Listener *)d;
	stop(l);
	l->model = obs_data_get_string(s, "model");
	l->bible = obs_data_get_string(s, "bible");
	l->target = obs_data_get_string(s, "target");
	l->verses.clear();
	std::ifstream file(l->bible);
	for (std::string line; std::getline(file, line);) {
		size_t tab = line.find('\t');
		if (tab != std::string::npos) l->verses[line.substr(0, tab)] = line.substr(tab + 1);
	}
	if (l->model.empty() || l->verses.empty()) return;
	l->running = true;
	l->worker = std::thread(work, l);
}

static void *create(obs_data_t *s, obs_source_t *)
{
	Listener *l = new Listener;
	resample_info from = {audio_output_get_sample_rate(obs_get_audio()), AUDIO_FORMAT_FLOAT_PLANAR, SPEAKERS_MONO};
	resample_info to = {WHISPER_SAMPLE_RATE, AUDIO_FORMAT_FLOAT_PLANAR, SPEAKERS_MONO};
	l->resampler = audio_resampler_create(&to, &from);
	update(l, s);
	return l;
}

static void destroy(void *d)
{
	Listener *l = (Listener *)d;
	stop(l);
	audio_resampler_destroy(l->resampler);
	delete l;
}

static obs_audio_data *filter(void *d, obs_audio_data *in)
{
	Listener *l = (Listener *)d;
	uint8_t *out[MAX_AV_PLANES] = {};
	uint32_t frames = 0;
	uint64_t offset = 0;
	const uint8_t *src[MAX_AV_PLANES] = {in->data[0]};
	if (l->running && audio_resampler_resample(l->resampler, out, &frames, &offset, src, in->frames)) {
		std::lock_guard<std::mutex> g(l->lock);
		const float *s = (const float *)out[0];
		l->audio.insert(l->audio.end(), s, s + frames);
		const size_t keep = 6 * WHISPER_SAMPLE_RATE; // last six seconds
		if (l->audio.size() > keep) l->audio.erase(l->audio.begin(), l->audio.end() - keep);
	}
	return in; // the sound itself is not changed
}

static obs_properties_t *properties(void *)
{
	obs_properties_t *p = obs_properties_create();
	obs_properties_add_path(p, "model", "Speech model (ggml-base.en.bin)", OBS_PATH_FILE, "*.bin", nullptr);
	obs_properties_add_path(p, "bible", "Bible file (kjv.tsv)", OBS_PATH_FILE, "*.tsv", nullptr);
	obs_properties_add_text(p, "target", "Name of the text source for verses", OBS_TEXT_DEFAULT);
	return p;
}

bool obs_module_load(void)
{
	static obs_source_info info = {};
	info.id = "church_screen_listener";
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_AUDIO;
	info.get_name = [](void *) { return "Church Screen Listener"; };
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.filter_audio = filter;
	info.get_properties = properties;
	obs_register_source(&info);
	return true;
}
