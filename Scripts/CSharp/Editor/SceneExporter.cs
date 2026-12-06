using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Text;
using UnityEngine;
#if UNITY_EDITOR
using UnityEditor;
#endif

namespace WiiSaber.UnitySceneExport
{
#if UNITY_EDITOR
    public static class SceneExporter
    {
        [MenuItem("Tools/Export Polyphase Scene")]
        public static void ExportSelected()
        {
            string path = EditorUtility.SaveFilePanel("Export Polyphase Scene", "", "scene.json", "json");
            if (string.IsNullOrEmpty(path)) return;
            Export(UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene(), path);
        }

        public static void Export(UnityEngine.SceneManagement.Scene scene, string path)
        {
            string dir = Path.GetDirectoryName(path);
            string baseName = Path.GetFileNameWithoutExtension(path);
            string assetsDir = Path.Combine(dir, baseName + "_Assets");
            Directory.CreateDirectory(assetsDir);

            var root = new SceneFile { name = scene.name };
            var exportedMeshes = new HashSet<string>();

            foreach (var go in scene.GetRootGameObjects())
                root.nodes.Add(Serialize(go.transform, assetsDir, exportedMeshes, 0));

            string json = JsonSerializer.Serialize(root);
            File.WriteAllText(path, json);
            Debug.Log($"Exported scene to {path} with meshes in {assetsDir}");
        }

        static NodeData Serialize(Transform t, string assetsDir, HashSet<string> exportedMeshes, int depth)
        {
            if (depth > 100)
            {
                Debug.LogWarning($"Serialization depth exceeded at {t.name}, skipping children");
                return null;
            }

            var n = new NodeData
            {
                name = t.gameObject.name,
                position = new float[] { t.localPosition.x, t.localPosition.y, t.localPosition.z },
                rotation = new float[] { t.localEulerAngles.x, t.localEulerAngles.y, t.localEulerAngles.z },
                scale = new float[] { t.localScale.x, t.localScale.y, t.localScale.z },
                active = t.gameObject.activeSelf
            };

            // Mesh
            var mf = t.GetComponent<MeshFilter>();
            if (mf != null && mf.sharedMesh != null)
            {
                string meshKey = mf.sharedMesh.GetInstanceID().ToString();
                if (!exportedMeshes.Contains(meshKey))
                {
                    ExportMesh(mf.sharedMesh, assetsDir);
                    exportedMeshes.Add(meshKey);
                }
                n.meshPath = SanitizeFileName(mf.sharedMesh.name) + ".obj";
                n.meshIsSkinned = mf.sharedMesh.bindposes.Length > 0;
            }

            foreach (Transform c in t)
            {
                var child = Serialize(c, assetsDir, exportedMeshes, depth + 1);
                if (child != null)
                    n.children.Add(child);
            }
            return n;
        }

        static void ExportMesh(Mesh mesh, string assetsDir)
        {
            string path = Path.Combine(assetsDir, SanitizeFileName(mesh.name) + ".obj");
            using (var sw = new StreamWriter(path))
            {
                sw.WriteLine("# Exported from Unity");
                sw.WriteLine($"# Mesh: {mesh.name}");
                sw.WriteLine($"# Vertices: {mesh.vertexCount}");
                sw.WriteLine($"# Triangles: {mesh.triangles.Length / 3}");

                // Vertices
                Vector3[] verts = mesh.vertices;
                for (int i = 0; i < verts.Length; i++)
                {
                    Vector3 v = verts[i];
                    sw.WriteLine($"v {v.x} {v.y} {v.z}");
                }

                // Normals
                if (mesh.normals.Length == verts.Length)
                {
                    for (int i = 0; i < mesh.normals.Length; i++)
                    {
                        Vector3 n = mesh.normals[i];
                        sw.WriteLine($"vn {n.x} {n.y} {n.z}");
                    }
                }

                // UVs
                if (mesh.uv.Length == verts.Length)
                {
                    for (int i = 0; i < mesh.uv.Length; i++)
                    {
                        Vector2 uv = mesh.uv[i];
                        sw.WriteLine($"vt {uv.x} {uv.y}");
                    }
                }

                // Faces
                int[] tris = mesh.triangles;
                bool hasNormals = mesh.normals.Length == verts.Length;
                bool hasUVs = mesh.uv.Length == verts.Length;
                for (int i = 0; i < tris.Length; i += 3)
                {
                    int a = tris[i] + 1;
                    int b = tris[i + 1] + 1;
                    int c = tris[i + 2] + 1;
                    if (hasNormals && hasUVs)
                        sw.WriteLine($"f {a}/{a}/{a} {b}/{b}/{b} {c}/{c}/{c}");
                    else if (hasNormals)
                        sw.WriteLine($"f {a}//{a} {b}//{b} {c}//{c}");
                    else if (hasUVs)
                        sw.WriteLine($"f {a}/{a} {b}/{b} {c}/{c}");
                    else
                        sw.WriteLine($"f {a} {b} {c}");
                }
            }
        }

        static string SanitizeFileName(string name)
        {
            foreach (char c in Path.GetInvalidFileNameChars())
                name = name.Replace(c, '_');
            return name;
        }
    }

    // Custom JSON serializer to avoid Unity's depth limit
    public static class JsonSerializer
    {
        static int s_Depth;
        static StringBuilder s_Builder;

        public static string Serialize(object obj)
        {
            s_Depth = 0;
            s_Builder = new StringBuilder();
            SerializeValue(obj);
            return s_Builder.ToString();
        }

        static void SerializeValue(object obj)
        {
            if (obj == null)
            {
                s_Builder.Append("null");
                return;
            }

            Type type = obj.GetType();
            if (type.IsPrimitive || type == typeof(string))
            {
                SerializePrimitive(obj);
                return;
            }

            if (type.IsArray || typeof(System.Collections.IList).IsAssignableFrom(type))
            {
                SerializeArray((System.Collections.IList)obj);
                return;
            }

            if (typeof(System.Collections.IDictionary).IsAssignableFrom(type))
            {
                SerializeDictionary((System.Collections.IDictionary)obj);
                return;
            }

            SerializeObject(obj);
        }

        static void SerializePrimitive(object obj)
        {
            if (obj is string s)
            {
                s_Builder.Append('"');
                s_Builder.Append(EscapeString(s));
                s_Builder.Append('"');
            }
            else if (obj is bool b)
            {
                s_Builder.Append(b ? "true" : "false");
            }
            else if (obj is float f)
            {
                s_Builder.Append(f.ToString("R", System.Globalization.CultureInfo.InvariantCulture));
            }
            else if (obj is double d)
            {
                s_Builder.Append(d.ToString("R", System.Globalization.CultureInfo.InvariantCulture));
            }
            else
            {
                s_Builder.Append(obj.ToString());
            }
        }

        static string EscapeString(string s)
        {
            return s.Replace("\\", "\\\\").Replace("\"", "\\\"").Replace("\n", "\\n").Replace("\r", "\\r").Replace("\t", "\\t");
        }

        static void SerializeArray(System.Collections.IList list)
        {
            s_Builder.Append('[');
            for (int i = 0; i < list.Count; i++)
            {
                if (i > 0) s_Builder.Append(',');
                SerializeValue(list[i]);
            }
            s_Builder.Append(']');
        }

        static void SerializeDictionary(System.Collections.IDictionary dict)
        {
            s_Builder.Append('{');
            bool first = true;
            foreach (var key in dict.Keys)
            {
                if (!first) s_Builder.Append(',');
                first = false;
                s_Builder.Append('"');
                s_Builder.Append(EscapeString(key.ToString()));
                s_Builder.Append("\":");
                SerializeValue(dict[key]);
            }
            s_Builder.Append('}');
        }

        static void SerializeObject(object obj)
        {
            if (s_Depth > 100)
            {
                s_Builder.Append("{}");
                return;
            }
            s_Depth++;
            s_Builder.Append('{');
            bool first = true;
            var fields = obj.GetType().GetFields(System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Instance);
            foreach (var f in fields)
            {
                if (!first) s_Builder.Append(',');
                first = false;
                s_Builder.Append('"');
                s_Builder.Append(EscapeString(f.Name));
                s_Builder.Append("\":");
                SerializeValue(f.GetValue(obj));
            }
            var props = obj.GetType().GetProperties(System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Instance);
            foreach (var p in props)
            {
                if (!p.CanRead || p.GetIndexParameters().Length > 0) continue;
                if (!first) s_Builder.Append(',');
                first = false;
                s_Builder.Append('"');
                s_Builder.Append(EscapeString(p.Name));
                s_Builder.Append("\":");
                SerializeValue(p.GetValue(obj));
            }
            s_Builder.Append('}');
            s_Depth--;
        }
    }

    public class SceneFile
    {
        public string name = "";
        public List<NodeData> nodes = new List<NodeData>();
    }

    public class NodeData
    {
        public string name = "";
        public float[] position = new float[3];
        public float[] rotation = new float[3];
        public float[] scale = new float[3] { 1, 1, 1 };
        public bool active = true;
        public List<NodeData> children = new List<NodeData>();
        public string meshPath = "";
        public bool meshIsSkinned = false;
    }
#endif
}
