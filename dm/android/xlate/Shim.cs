// What xlate.csproj leaves out of dmsh_xlate.csproj's build: the source digest its target writes, and the resource reader of Ryujinx.Common, which only the GLSL back end calls (this tool writes SPIR-V).
static partial class SwshXlate { const string SourceSha = "android"; }
namespace Ryujinx.Common.Utilities { }
namespace Ryujinx.Common
{
    static class EmbeddedResources { public static string ReadAllText(string name) => throw new System.NotSupportedException("GLSL output: " + name); }
}
