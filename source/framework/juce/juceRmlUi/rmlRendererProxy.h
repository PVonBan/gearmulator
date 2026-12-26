#pragma once

#include <atomic>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <variant>

#include "RmlUi/Core/RenderInterface.h"

namespace juce
{
	class Image;
}

namespace juceRmlUi
{
	class DataProvider;
	struct CanvasFrame;

	class RendererProxy : public Rml::RenderInterface
	{
	public:
		using Func = std::function<void()>;
		using Handle = uintptr_t;
		static constexpr Handle InvalidHandle = 0;

		enum HandleType
		{
			HandleTypeCompiledGeometry,
			HandleTypeTexture,
			HandleTypeCompiledFilter,
			HandleTypeCompiledShader,
			HandleTypeLayer
		};

		struct RendererConfig
		{
			bool canLayer = true;
			bool canFilter = true;
			bool canShader = true;
		};

		// we need strongly typed handles to avoid confusion between different types of handles, they all have the same underlying type
		template<typename T, HandleType HT>
		struct StrongHandle
		{
			using Type = T;
			static constexpr HandleType MyHandleType = HT;

			explicit StrongHandle(const Handle _handle) : handle(_handle) {}

			StrongHandle(StrongHandle&&) noexcept = default;
			StrongHandle(const StrongHandle&) = default;

			Handle handle;
		};

		using HandleCompiledGeometry = StrongHandle<Rml::CompiledGeometryHandle, HandleTypeCompiledGeometry>;
		using HandleTexture = StrongHandle<Rml::TextureHandle, HandleTypeTexture>;
		using HandleCompiledFilter = StrongHandle<Rml::CompiledFilterHandle, HandleTypeCompiledFilter>;
		using HandleCompiledShader = StrongHandle<Rml::CompiledShaderHandle, HandleTypeCompiledShader>;
		using HandleLayer = StrongHandle<Rml::LayerHandle, HandleTypeLayer>;

		using HandleVariant = std::variant<HandleCompiledGeometry, HandleTexture, HandleCompiledFilter, HandleCompiledShader, HandleLayer>;

		explicit RendererProxy(Rml::CoreInstance& _coreInstance, DataProvider& _dataProvider);
		~RendererProxy() override;

		// Rml::RenderInterface overrides
		Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> _vertices, Rml::Span<const int> _indices) override;
		void RenderGeometry(Rml::CompiledGeometryHandle _geometry, Rml::Vector2f _translation, Rml::TextureHandle _texture) override;
		void ReleaseGeometry(Rml::CompiledGeometryHandle _geometry) override;
		Rml::TextureHandle LoadTexture(Rml::Vector2i& _textureDimensions, const Rml::String& _source) override;
		Rml::TextureHandle GenerateTexture(Rml::Span<const unsigned char> _source, Rml::Vector2i _sourceDimensions) override;
		bool UpdateTexture(Rml::TextureHandle _texture, Rml::Span<const unsigned char> _source, Rml::Vector2i _sourceDimensions) override;
		void ReleaseTexture(Rml::TextureHandle _texture) override;
		void EnableScissorRegion(bool _enable) override;
		void SetScissorRegion(Rml::Rectanglei _region) override;
		void EnableClipMask(bool _enable) override;
		void RenderToClipMask(Rml::ClipMaskOperation _operation, Rml::CompiledGeometryHandle _geometry, Rml::Vector2f _translation) override;
		void SetTransform(const Rml::Matrix4f* _transform) override;
		Rml::LayerHandle PushLayer() override;
		void CompositeLayers(Rml::LayerHandle _source, Rml::LayerHandle _destination, Rml::BlendMode _blendMode, Rml::Span<const Rml::CompiledFilterHandle> _filters) override;
		void PopLayer() override;
		Rml::TextureHandle SaveLayerAsTexture() override;
		Rml::CompiledFilterHandle SaveLayerAsMaskImage() override;
		Rml::CompiledFilterHandle CompileFilter(const Rml::String& _name, const Rml::Dictionary& _parameters) override;
		void ReleaseFilter(Rml::CompiledFilterHandle _filter) override;
		Rml::CompiledShaderHandle CompileShader(const Rml::String& _name, const Rml::Dictionary& _parameters) override;
		void RenderShader(Rml::CompiledShaderHandle _shader, Rml::CompiledGeometryHandle _geometry, Rml::Vector2f _translation, Rml::TextureHandle _texture) override;
		void ReleaseShader(Rml::CompiledShaderHandle _shader) override;

		bool executeRenderFunctions();
		bool hasRenderFunctions();

		void finishFrame();
		CanvasFrame& enableCanvasFrame();
		CanvasFrame* canvasFrame() const { return m_canvasFrame.get(); }
		bool discardRepeatedDraws(bool _discard);

		// A frame that draws exactly what the last one drew is not sent to the renderer: the screen already shows
		// it. RmlUi has no "nothing changed" flag, so every draw call of the frame is hashed between
		// beginFrameSignature() and discardUnchangedFrame(); the latter drops the frame and returns true when it
		// matches the previous one and nothing but draw calls was queued.
		void beginFrameSignature(uintptr_t _viewport);
		bool discardUnchangedFrame();
		void invalidateFrameSignature();
		// 0 unchanged, 1 first frame, 2 work queued before the frame, 3 resources made in the frame, 4 last frame
		// not drawn yet, 5 different draw calls
		int lastDrawReason() const { return m_lastDrawReason; }

		void setRenderer(RenderInterface* _renderer, const RendererConfig& _config);

		void setTextureParameters(const uint32_t _maxTextureSize, const bool _npotTextureSupported);

		uint32_t getMaximumTextureSize() const { return m_maxTextureSize; }
		uint32_t getValidTextureSize(uint32_t _size) const;

		bool supportsNpotTextures() const { return m_npotTextureSupported; }

	private:
		bool loadImage(juce::Image& _image, Rml::Vector2i& _textureDimensions, const Rml::String& _source) const;

		DataProvider& getDataProvider() const { return m_dataProvider; }

		void addRenderFunction(Func _func);
		void addRenderFunction(Handle _dummy, const Func& _func);

		Handle createDummyHandle()
		{
			std::lock_guard lock(m_mutex);
			return m_nextHandle++;
		}

		template<typename T>
		void addHandle(Handle _dummy, Handle _real)
		{
			T h(_real);
			HandleVariant v(h);
			std::lock_guard lock(m_mutex);
			m_handles.insert({_dummy, v});
		}

		template<typename T>
		Handle getRealHandle(const Handle _dummy)
		{
			std::lock_guard lock(m_mutex);
			auto it = m_handles.find(_dummy);
			if (it != m_handles.end())
			{
				T* strongHandle = std::get_if<T>(&it->second);
				if (!strongHandle)
					return InvalidHandle;
				return strongHandle->handle;
			}
			return InvalidHandle;
		}

		void removeHandle(const Handle _dummy)
		{
			std::lock_guard lock(m_mutex);
			m_handles.erase(_dummy);
			m_restoreContextFuncs.erase(_dummy);
		}

		bool exists(const Handle _dummy)
		{
			std::lock_guard lock(m_mutex);
			return m_handles.find(_dummy) != m_handles.end();
		}

		template<typename T>
		std::vector<std::remove_const_t<T>> copySpan(const Rml::Span<T>& _span)
		{
			std::vector<std::remove_const_t<T>> vertices(_span.size());
			std::copy(_span.begin(), _span.end(), vertices.begin());
			return vertices;
		}

		void frameSig(std::initializer_list<uintptr_t> _values);
		// A layer gets a new handle in every frame, the signature uses its place among the layers of the frame. An
		// element with a filter (the glow of CandyVerb's display) made every frame count as a change otherwise.
		uintptr_t layerIndex(Rml::LayerHandle _layer) const;
		std::vector<Rml::LayerHandle> m_sigLayers;

		uint64_t m_sigHash = 0;
		uint64_t m_sigPrevHash = 0;
		size_t m_sigCount = 0;
		size_t m_sigQueued = 0;
		bool m_sigActive = false;
		bool m_sigPrevValid = false;
		int m_lastDrawReason = 0;

		std::unique_ptr<CanvasFrame> m_canvasFrame;
		DataProvider& m_dataProvider;

		uint32_t m_maxTextureSize = 4096;
		bool m_npotTextureSupported = true;

		Handle m_nextHandle = 1;
		Rml::RenderInterface* m_renderer = nullptr;
		// setRenderer() writes these from whichever thread tears the renderer down - openGLContextClosing()
		// runs on the GL thread - while the render callbacks below read them on the message thread. Relaxed
		// is enough: they gate a capability, not an ordering, and the switch drops everything the old
		// renderer produced anyway.
		bool canLayer() const { return m_canLayer.load(std::memory_order_relaxed); }
		bool canFilter() const { return m_canFilter.load(std::memory_order_relaxed); }
		bool canShader() const { return m_canShader.load(std::memory_order_relaxed); }

		std::atomic<bool> m_canLayer{true};
		std::atomic<bool> m_canFilter{true};
		std::atomic<bool> m_canShader{true};
		std::mutex m_mutex;
		std::mutex m_mutexRender;
		std::vector<Func> m_enqueuedFunctions;
		std::vector<std::vector<Func>> m_renderFunctions;
		std::vector<Func> m_renderFunctionsToExecute;
		std::unordered_map<Handle, HandleVariant> m_handles;

		std::unordered_map<Handle, Func> m_restoreContextFuncs;

		std::stack<Handle> m_layerHandles;
	};
}
