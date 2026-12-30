#pragma once

#include <multiplayer/platform/windows/VideoSurface.hpp>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>

namespace multiplayer::platform::windows
{
    /// One optional Media Foundation lease. No static imports from the optional Windows media feature.
    class Media final
    {
    private:
        /// @tparam T Exact Windows SDK declaration.
        /// @param name Exported platform entry point.
        /// @return Checked address in the system Media Foundation module.
        template <typename T>
        T Function(const char* name) const
        {
            const auto address = module ? GetProcAddress(module.get(), name) : nullptr;
            if (!address)
                winrt::throw_hresult(E_NOTIMPL);
            return reinterpret_cast<T>(address);
        }

        /// Keep the runtime loaded until all codecs and samples have been released.
        std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> module{ LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), FreeLibrary };
        const decltype(&MFShutdown) shutdown = Function<decltype(&MFShutdown)>("MFShutdown"); ///< Balance a successful startup.

    public:
        /// Start local codecs only, without Media Foundation networking.
        Media();
        /// Balance startup on the owning worker thread.
        ~Media();

        /// @param quality Negotiated image dimensions and rate.
        /// @param compressed H.264 for the bitstream, NV12 for raw frames.
        /// @return A valid single-stream format.
        winrt::com_ptr<IMFMediaType> Type(ShareQuality quality, bool compressed) const;

        /// @param capacity Bytes available for a single input or output.
        /// @param alignment Transform-required alignment mask.
        /// @return A sample with one empty buffer.
        winrt::com_ptr<IMFSample> Sample(DWORD capacity, DWORD alignment = 0) const;

        const decltype(&MFTEnumEx) Enumerate = Function<decltype(&MFTEnumEx)>("MFTEnumEx");                                                                ///< Enumerate hardware encoders.
        const decltype(&MFCreateAttributes) Attributes = Function<decltype(&MFCreateAttributes)>("MFCreateAttributes");                                    ///< Video allocator options.
        const decltype(&MFCreateDXGIDeviceManager) Manager = Function<decltype(&MFCreateDXGIDeviceManager)>("MFCreateDXGIDeviceManager");                  ///< Connect D3D to a transform.
        const decltype(&MFCreateVideoSampleAllocatorEx) Allocator = Function<decltype(&MFCreateVideoSampleAllocatorEx)>("MFCreateVideoSampleAllocatorEx"); ///< Recycle surfaces when the MFT releases them.

    private:
        const decltype(&MFCreateMediaType) type = Function<decltype(&MFCreateMediaType)>("MFCreateMediaType");                                 ///< Format factory.
        const decltype(&MFCreateSample) sample = Function<decltype(&MFCreateSample)>("MFCreateSample");                                        ///< Sample factory.
        const decltype(&MFCreateAlignedMemoryBuffer) buffer = Function<decltype(&MFCreateAlignedMemoryBuffer)>("MFCreateAlignedMemoryBuffer"); ///< CPU staging for codecs.
    };

    /// A borrowed CPU mapping. Lock and unlock are balanced even on transform failure.
    class Mapping final
    {
    public:
        /// @param sample Owning compressed or uncompressed sample.
        /// @param write Whether to expose the full capacity for writing.
        explicit Mapping(IMFSample* sample, bool write = false);
        /// Release the memory view before the sample goes back to its allocator.
        ~Mapping();
        Mapping(const Mapping&) = delete;
        Mapping& operator=(const Mapping&) = delete;

        /// @param length Actual bytes supplied to a mapped encoder input.
        void Commit(DWORD length);

        std::span<BYTE> Bytes; ///< Valid data on read or the entire capacity on write.

    private:
        winrt::com_ptr<IMFMediaBuffer> buffer; ///< Holds the lock for this scope.
    };

    /// Native video sample storage managed by Media Foundation.
    struct Texture
    {
        /// @param sample GPU or CPU sample.
        /// @note Surface remains empty if the transform delivered a CPU sample.
        explicit Texture(IMFSample* sample);

        winrt::com_ptr<ID3D11Texture2D> Surface; ///< Codec-owned input or output allocation.
        UINT Slice = 0;                          ///< Index in an array of reference pictures.
    };

    /// Common negotiation and bounded input/output handling for H.264 Media Foundation transforms.
    class MediaTransform final
    {
    public:
        /// @param service Lease kept alive by the stream.
        /// @param settings Fixed stream configuration.
        /// @param codec MFT activated by the caller.
        /// @param encode Encoder if true, decoder otherwise.
        MediaTransform(const Media& service, ShareQuality settings, winrt::com_ptr<IMFTransform> codec, bool encode);
        /// Discard delayed output and release all driver references to the D3D device.
        ~MediaTransform();

        /// @param gpu Optional device for DXVA decode or texture-based encode.
        void Start(ID3D11Device* gpu);
        /// @return An encoder input, or null during surface backpressure.
        winrt::com_ptr<IMFSample> Allocate();
        /// @param sample Complete input frame.
        /// @param key Whether to request a fresh IDR.
        void Send(IMFSample* sample, bool key);
        /// @return Output sample, or null when the codec needs more input.
        winrt::com_ptr<IMFSample> Receive();
        /// @return True while the transform has capacity for another input.
        bool IsReady() const noexcept;

        unsigned Stride = 0;           ///< CPU decoder luma pitch.
        unsigned Rows = 0;             ///< Luma plane rows including decoder padding.
        std::vector<std::byte> Header; ///< Optional sequence parameter sets supplied outside the samples.

    private:
        /// Select output after the initial SPS or a format change.
        void Output();
        /// @return True if the next asynchronous output is ready, or the codec is synchronous.
        bool Available();

        const Media& media;                             ///< Factories for this stream.
        ShareQuality quality;                           ///< Already validated by the network layer.
        winrt::com_ptr<IMFTransform> transform;         ///< Negotiated H.264 codec.
        winrt::com_ptr<IMFMediaEventGenerator> events;  ///< Hardware encoder notifications.
        winrt::com_ptr<IMFDXGIDeviceManager> manager;   ///< Shared capture or decoding device.
        winrt::com_ptr<IMFVideoSampleAllocatorEx> pool; ///< Leases inputs until the encoder returns them.
        winrt::com_ptr<IMFSample> scratch;              ///< Reusable output for transforms without an allocator.
        bool encoding;                                  ///< Compressed output when true.
        unsigned capacity = 0;                          ///< Pending METransformNeedInput notifications.
        LONGLONG clock = 0;                             ///< Input time in 100 ns units.
    };
}
