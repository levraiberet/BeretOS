// Les boutons des boites de message et de fichiers de Mono sont en anglais, sans traduction possible : on remplace
// ces chaines dans System.Windows.Forms de la racine .NET (compile et lance par « magasin » apres installation).
using System;
using System.Collections.Generic;
using System.IO;
using Mono.Cecil;
using Mono.Cecil.Cil;

class Francais {
	static readonly Dictionary<string, string> T = new Dictionary<string, string> {
		{"Cancel", "Annuler"}, {"Yes", "Oui"}, {"No", "Non"}, {"Abort", "Abandonner"}, {"Retry", "Réessayer"}, {"Ignore", "Ignorer"},
		{"&Yes", "&Oui"}, {"&No", "&Non"}, {"&Abort", "A&bandonner"}, {"&Retry", "&Réessayer"}, {"&Ignore", "&Ignorer"}, {"&Cancel", "&Annuler"},
		{"Open", "Ouvrir"}, {"Save", "Enregistrer"}, {"&Open", "&Ouvrir"}, {"&Save", "&Enregistrer"}, {"Save As", "Enregistrer sous"},
		{"File name:", "Nom :"}, {"File &name:", "&Nom :"}, {"Files of type:", "Type :"}, {"Files of &type:", "&Type :"}, {"Look in:", "Dossier :"}, {"Save in:", "Dossier :"}, {"Save as type:", "Type :"}, {"Open Readonly", "Lecture seule"}, {"Help", "Aide"},
		{"Recently used", "Récents"}, {"Desktop", "Bureau"}, {"Personal", "Documents"}, {"My Computer", "Ordinateur"}, {"My Network", "Réseau"}, {"My Recent Documents", "Récents"},
		{"Browse For Folder", "Choisir un dossier"}, {"Make New Folder", "Nouveau dossier"}, {"New Folder", "Nouveau dossier"},
		{"\"{0}\" already exists. Do you want to overwrite it?", "« {0} » existe déjà. Le remplacer ?"},
		{"\"{0}\" does not exist. Do you want to create it?", "« {0} » n'existe pas. Le créer ?"},
		{"\"{0}\" does not exist. Please verify that you have entered the correct directory name.", "« {0} » n'existe pas. Vérifiez le nom du dossier."},
		{"\"{0}\" does not exist. Please verify that you have entered the correct file name.", "« {0} » n'existe pas. Vérifiez le nom du fichier."},
		{"An unhandled exception has occurred in you application. If you click Ignore the application will ignore this error and attempt to continue. If you click Abort, the application will quit immediately.",
		 "Une erreur s'est produite dans ce programme. « Ignorer » tente de continuer, « Abandonner » le ferme tout de suite."},
		{"Show &Details", "Afficher les &détails"}, {"Hide &Details", "Masquer les &détails"} };
	static int n;
	static void Type_(TypeDefinition t, bool dialogue) {
		dialogue |= t.Name.Contains("MessageBox") || t.Name.Contains("FileDialog") || t.Name.Contains("FolderBrowser") || t.Name == "PopupButtonPanel" || t.Name == "ThreadExceptionDialog" || t.Name == "ColorDialog" || t.Name == "FontDialog";
		foreach (var s in t.NestedTypes) Type_(s, dialogue);
		if (!dialogue) return; // ailleurs, ces mots peuvent etre des noms internes
		foreach (var m in t.Methods) {
			if (!m.HasBody) continue;
			foreach (var i in m.Body.Instructions) {
				string v;
				if (i.OpCode == OpCodes.Ldstr && T.TryGetValue((string)i.Operand, out v)) { i.Operand = v; n++; }
			}
		}
	}
	static int Main(string[] a) {
		var tmp = a[0] + ".fr";
		using (var asm = AssemblyDefinition.ReadAssembly(new MemoryStream(File.ReadAllBytes(a[0])))) {
			foreach (var t in asm.MainModule.Types) Type_(t, false);
			asm.Name.HasPublicKey = true; // la signature n'est pas verifiee par Mono ; le nom complet doit rester le meme
			asm.Write(tmp);
		}
		File.Delete(a[0]);
		File.Move(tmp, a[0]);
		Console.WriteLine(n + " textes traduits");
		return 0;
	}
}
