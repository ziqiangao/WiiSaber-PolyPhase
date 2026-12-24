KeyboardKey = {}

function KeyboardKey:Create()
    self.Node = Property.Create(DatumType.Node,nil)
end

function KeyboardKey:OnActivated()
    self.Node:EmitSignal("Key",self:GetName())
end