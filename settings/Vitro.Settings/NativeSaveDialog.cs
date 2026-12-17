using System.Runtime.InteropServices;
using System.Runtime.Versioning;

namespace Vitro.Settings;

// Native Win32 IFileSaveDialog, as NativeFileDialog is for opening: works elevated and unelevated.
internal static class NativeSaveDialog
{
    private const uint ClsctxInprocServer = 0x1;
    private const uint CoinitApartmentThreaded = 0x2;
    private const int RpcEChangedMode = unchecked((int)0x80010106);
    private const uint SigdnFileSysPath = 0x80058000;
    private const uint FosOverwritePrompt = 0x2, FosNoChangeDir = 0x8, FosForceFileSystem = 0x40, FosPathMustExist = 0x800;
    private static readonly Guid ClsidFileSaveDialog = new("C0B4E2F3-BA21-4773-8DBA-335EC946EB8B");
    private static int _dialogOpen;

    // A path to save to, `fileName` suggested, of the one type (`filterName`, `extension` such as ".vitro-backup"); null: cancelled.
    [SupportedOSPlatform("windows")]
    internal static string? PickSavePath(IntPtr ownerHwnd, string fileName, string filterName, string extension, Action<Exception>? onError = null)
    {
        if (Interlocked.CompareExchange(ref _dialogOpen, 1, 0) != 0) return null;
        try
        {
            int coHr = CoInitializeEx(IntPtr.Zero, CoinitApartmentThreaded);
            if (coHr is < 0 and not RpcEChangedMode) { Report(coHr, onError); return null; }
            try { return Run(ownerHwnd, fileName, filterName, extension, onError); }
            catch (COMException ex) when (NativeFileDialog.IsCancelledHResult(ex.HResult)) { return null; }
            catch (COMException ex) { Report(ex.HResult, onError); return null; }
            finally { if (coHr >= 0) CoUninitialize(); }
        }
        finally
        {
            Interlocked.Exchange(ref _dialogOpen, 0);
        }
    }

    [SupportedOSPlatform("windows")]
    private static string? Run(IntPtr owner, string fileName, string filterName, string extension, Action<Exception>? onError)
    {
        int hr = CoCreateInstance(ClsidFileSaveDialog, IntPtr.Zero, ClsctxInprocServer, typeof(IFileSaveDialog).GUID, out var dialog);
        if (hr < 0 || dialog == null) { Report(hr, onError); return null; }
        try
        {
            _ = dialog.SetOptions(FosOverwritePrompt | FosNoChangeDir | FosForceFileSystem | FosPathMustExist);
            _ = dialog.SetFileTypes(1, [new FilterSpec(filterName, "*" + extension)]);
            _ = dialog.SetFileTypeIndex(1);
            _ = dialog.SetDefaultExtension(extension.TrimStart('.'));
            _ = dialog.SetFileName(fileName);
            hr = dialog.Show(owner);
            if (NativeFileDialog.IsCancelledHResult(hr)) return null;
            if (hr < 0 || dialog.GetResult(out var item) < 0 || item == null) { Report(hr, onError); return null; }
            try
            {
                if (item.GetDisplayName(SigdnFileSysPath, out IntPtr text) < 0 || text == IntPtr.Zero) return null;
                try { return Marshal.PtrToStringUni(text); }
                finally { Marshal.FreeCoTaskMem(text); }
            }
            finally
            {
                Marshal.FinalReleaseComObject(item);
            }
        }
        finally
        {
            Marshal.FinalReleaseComObject(dialog);
        }
    }

    private static void Report(int hr, Action<Exception>? onError)
    {
        if (hr >= 0) hr = unchecked((int)0x80004005);
        var ex = Marshal.GetExceptionForHR(hr) ?? new InvalidOperationException($"NativeSaveDialog failed with HRESULT 0x{hr:X8}");
        AppLog.Warn($"settings: save dialog failed: 0x{ex.HResult:X8} ({ex.Message})");
        onError?.Invoke(ex);
    }

    [DllImport("ole32.dll")]
    private static extern int CoInitializeEx(IntPtr reserved, uint coInit);

    [DllImport("ole32.dll")]
    private static extern void CoUninitialize();

    [DllImport("ole32.dll")]
    private static extern int CoCreateInstance(in Guid rclsid, IntPtr pUnkOuter, uint dwClsContext, in Guid riid,
        [MarshalAs(UnmanagedType.Interface)] out IFileSaveDialog? ppv);

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private readonly struct FilterSpec(string name, string spec)
    {
        [MarshalAs(UnmanagedType.LPWStr)] public readonly string Name = name;
        [MarshalAs(UnmanagedType.LPWStr)] public readonly string Spec = spec;
    }

    [ComImport, Guid("43826d1e-e718-42ee-bc55-a1e261c37bfe"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IShellItem
    {
        [PreserveSig] int BindToHandler(IntPtr pbc, in Guid bhid, in Guid riid, out IntPtr ppv);
        [PreserveSig] int GetParent(out IShellItem? ppsi);
        [PreserveSig] int GetDisplayName(uint sigdnName, out IntPtr ppszName);
        [PreserveSig] int GetAttributes(uint sfgaoMask, out uint psfgaoAttribs);
        [PreserveSig] int Compare(IShellItem psi, uint hint, out int piOrder);
    }

    [ComImport, Guid("84bccd23-5fde-4cdb-aea4-af64b83d78ab"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IFileSaveDialog
    {
        // IModalWindow
        [PreserveSig] int Show(IntPtr hwndOwner);
        // IFileDialog
        [PreserveSig] int SetFileTypes(uint cFileTypes, [MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 0)] FilterSpec[] rgFilterSpec);
        [PreserveSig] int SetFileTypeIndex(uint iFileType);
        [PreserveSig] int GetFileTypeIndex(out uint piFileType);
        [PreserveSig] int Advise(IntPtr pfde, out uint pdwCookie);
        [PreserveSig] int Unadvise(uint dwCookie);
        [PreserveSig] int SetOptions(uint fos);
        [PreserveSig] int GetOptions(out uint pfos);
        [PreserveSig] int SetDefaultFolder(IShellItem psi);
        [PreserveSig] int SetFolder(IShellItem psi);
        [PreserveSig] int GetFolder(out IShellItem? ppsi);
        [PreserveSig] int GetCurrentSelection(out IShellItem? ppsi);
        [PreserveSig] int SetFileName([MarshalAs(UnmanagedType.LPWStr)] string pszName);
        [PreserveSig] int GetFileName(out IntPtr pszName);
        [PreserveSig] int SetTitle([MarshalAs(UnmanagedType.LPWStr)] string pszTitle);
        [PreserveSig] int SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string pszText);
        [PreserveSig] int SetFileNameLabel([MarshalAs(UnmanagedType.LPWStr)] string pszLabel);
        [PreserveSig] int GetResult(out IShellItem? ppsi);
        [PreserveSig] int AddPlace(IShellItem psi, int fdap);
        [PreserveSig] int SetDefaultExtension([MarshalAs(UnmanagedType.LPWStr)] string pszDefaultExtension);
        [PreserveSig] int Close(int hr);
        [PreserveSig] int SetClientGuid(in Guid guid);
        [PreserveSig] int ClearClientData();
        [PreserveSig] int SetFilter(IntPtr pFilter);
        // IFileSaveDialog
        [PreserveSig] int SetSaveAsItem(IShellItem psi);
        [PreserveSig] int SetProperties(IntPtr pStore);
        [PreserveSig] int SetCollectedProperties(IntPtr pList, int fAppendDefault);
        [PreserveSig] int GetProperties(out IntPtr ppStore);
        [PreserveSig] int ApplyProperties(IShellItem psi, IntPtr pStore, IntPtr hwnd, IntPtr pSink);
    }
}
