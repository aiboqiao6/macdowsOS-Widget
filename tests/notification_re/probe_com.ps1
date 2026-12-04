Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class NotificationComProbe {
 [DllImport("ole32.dll")] static extern int CoCreateInstance(ref Guid clsid,IntPtr outer,uint context,ref Guid iid,out IntPtr instance);
 public static string Query(string clsidText,string iidText) {
  Guid clsid=new Guid(clsidText), unknown=new Guid("00000000-0000-0000-C000-000000000046"), iid=new Guid(iidText);
  IntPtr instance=IntPtr.Zero, requested=IntPtr.Zero;
  int create=CoCreateInstance(ref clsid,IntPtr.Zero,4,ref unknown,out instance);
  if(create<0) return String.Format("Create=0x{0:X8}",create);
  try {
   int query=Marshal.QueryInterface(instance,in iid,out requested);
   return String.Format("Create=0x{0:X8}; QueryInterface=0x{1:X8}",create,query);
  } finally { if(requested!=IntPtr.Zero) Marshal.Release(requested); if(instance!=IntPtr.Zero) Marshal.Release(instance); }
 }
}
'@
$result=[ordered]@{
 Elevated=([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
 Controller=[NotificationComProbe]::Query('1FFE4FFD-25B1-40B1-A1EA-EF633353BB4E','2537D644-8C2F-4449-B8B6-10928822630C')
 Controller2=[NotificationComProbe]::Query('1FFE4FFD-25B1-40B1-A1EA-EF633353BB4E','9DA9EFA7-88AF-4D5E-B04E-D2C0B19101A9')
 Settings=[NotificationComProbe]::Query('D18705BE-FC2F-44C8-AEFF-1CD49AEA8FC1','443B1739-3779-4ABA-953B-9E4FF84DD4B6')
}
$result | ConvertTo-Json
