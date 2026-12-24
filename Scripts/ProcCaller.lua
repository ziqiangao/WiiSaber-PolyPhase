ProcCaller = {}

function ProcCaller:Create()
    self.Node = Property.Create(DatumType.Node,nil)
    self.Proc = Property.Create(DatumType.String,"")
end

function ProcCaller:Tick(deltaTime)
end

function ProcCaller:OnActivated()
    self.Node:EmitSignal(self.Proc)
    Audio.PlaySound2D(LoadAsset("MenuClick0"),1,1)
end
